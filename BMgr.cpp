#include "header.h"

bFrame buf[DEFBUFSIZE];

// BCB 构造函数实现
BCB::BCB() : page_id(-1), frame_id(-1), latch(0), count(0), dirty(0), next(nullptr), ref_bit(0) {}

//SelectVictim
// 实现 CLOCK 置换逻辑：用 clockHand 循环查找 ref_bit==0 且可替换的帧。

// AttachPageToFrame
// 新页插入时，需将对应帧的 ref_bit 设为 1。


BMgr::BMgr(DSMgr* dsmgr, AlgorithmType algorithmType)
     : dsMgr(dsmgr), clockHand(0), totalRequests(0), hitCount(0), algorithmType(algorithmType) {
    for (int i = 0; i < DEFBUFSIZE; ++i) {
        frame2pageTable[i] = -1;
        page2bcbTable[i] = nullptr;
        frame2bcbTable[i] = nullptr;
        lruIter[i] = lruList.end();
    }
}


int BMgr::AllocFreeFrame() {
	for (int i = 0; i < DEFBUFSIZE; ++i) {
		if (frame2pageTable[i] == -1) return i;
	}
	return -1;
}

BCB* BMgr::FindBCBByPage(int page_id) {
	int bucket = Hash(page_id);
	BCB* cursor = page2bcbTable[bucket];
	while (cursor) {
		if (cursor->page_id == page_id) return cursor;
		cursor = cursor->next;
	}
	return nullptr;
}

int BMgr::FixPage(int page_id, int prot) { //把某个磁盘页固定（fixed）到缓冲区的一个帧里
	totalRequests++;
	BCB* cursor = FindBCBByPage(page_id); // 查找是否已在缓冲区
    switch (algorithmType) {
        case LRU: 
            if (cursor) {
                hitCount++;
                cursor->count += 1;//
                InsertLRU(cursor->frame_id);
                return cursor->frame_id;
            }
            break;
        case CLOCK: 
            if (cursor) {
                hitCount++;
                cursor->count += 1;//
                cursor->ref_bit = 1; // 设置引用位
                return cursor->frame_id;
            }
            break;
        default:
            break;
    }

	//todo
    int target_frame = AllocFreeFrame();
    if (target_frame == -1) {
        target_frame = SelectVictim();
        if (target_frame == -1) return -1;
        int evicted_page = frame2pageTable[target_frame];
        if (evicted_page != -1) RemoveBCB(nullptr, evicted_page);
    }

    AttachPageToFrame(page_id, target_frame);
    if (dsMgr) {
        buf[target_frame] = dsMgr->ReadPage(page_id);
    }
    return target_frame;
}

void BMgr::AttachPageToFrame(int page_id, int frame_id) {
	frame2pageTable[frame_id] = page_id;
	int bucket = Hash(page_id);
	BCB* newEntry = new BCB();
	newEntry->page_id = page_id;
	newEntry->frame_id = frame_id;
	newEntry->count = 1;
	newEntry->dirty = 0;
	newEntry->next = page2bcbTable[bucket];
	page2bcbTable[bucket] = newEntry;
	frame2bcbTable[frame_id] = newEntry;
	InsertLRU(frame_id);
}

std::pair<int, int> BMgr::FixNewPage() { //在缓冲区中“固定”一个刚创建的磁盘页
    int page_id = -1;
    if (dsMgr) {
        page_id = dsMgr->GetNumPages();
		if(page_id >= MAXPAGES) return {-1, -1};
        dsMgr->IncNumPages();
    } else {
        return {-1, -1};
    }

	int target_frame = AllocFreeFrame();
	if (target_frame == -1) {
		target_frame = SelectVictim();
		if (target_frame == -1) return {-1, -1};
		int evicted_page = frame2pageTable[target_frame];
		if (evicted_page != -1) RemoveBCB(nullptr, evicted_page);
	}

	AttachPageToFrame(page_id, target_frame);
	return {page_id, target_frame};
}

int BMgr::UnfixPage(int page_id) {
	BCB* target = FindBCBByPage(page_id);
	if (target && target->count > 0) {
		target->count -= 1;
		if (target->count == 0) {
            target->latch = 0;  // 解锁，允许被置换
        }
		return target->frame_id;
	}
	return -1;
}

int BMgr::NumFreeFrames() {
	int cnt = 0;
	for (int i = 0; i < DEFBUFSIZE; ++i) {
		if (frame2pageTable[i] == -1) ++cnt;
	}
	return cnt;
}

int BMgr::SelectVictim() {
    // 从 LRU 尾部（最久未使用）向前找第一个 count == 0 的帧
    for (auto rit = lruList.rbegin(); rit != lruList.rend(); ++rit) {
        int fr = *rit;
        BCB* cb = frame2bcbTable[fr];
        if (cb && cb->count == 0) {
            return fr;
        }
    }
    return -1; // 所有页都被固定
}


int BMgr::Hash(int page_id) {
	return page_id % DEFBUFSIZE;
}

bool BMgr::RemoveBCB(BCB* /*ptr*/, int page_id) {
    int bucket = Hash(page_id);
    BCB** prev = &page2bcbTable[bucket];
    while (*prev) {
        if ((*prev)->page_id == page_id) {
            BCB* toDelete = *prev;
            *prev = (*prev)->next;
            int frame_id = toDelete->frame_id;
            if (frame_id >= 0 && frame_id < DEFBUFSIZE) {
                // 校验写回是否成功
                if (toDelete->dirty && dsMgr) {
                    if (dsMgr->WritePage(toDelete->page_id, buf[frame_id])==-1) {
                        delete toDelete;
                        return false; // 写回失败
                    }
                }
                frame2pageTable[frame_id] = -1;
                frame2bcbTable[frame_id] = nullptr;
                RemoveLRU(frame_id);
            }
            delete toDelete;
            return true; // 成功
        }
        prev = &(*prev)->next;
    }
    return false;
}

void BMgr::SetDirty(int frame_id) {
	BCB* target = frame2bcbTable[frame_id];
	if (target) target->dirty = 1;
}

void BMgr::UnsetDirty(int frame_id) {
	BCB* target = frame2bcbTable[frame_id];
	if (target) target->dirty = 0;
}

void BMgr::WriteDirtys() {
	for (int i = 0; i < DEFBUFSIZE; ++i) {
		if (frame2pageTable[i] == -1) continue;
		BCB* cb = frame2bcbTable[i];
		if (cb && cb->dirty) {
			if (dsMgr) {
				dsMgr->WritePage(cb->page_id, buf[i]);
			}
			cb->dirty = 0;
		}
	}
}

void BMgr::PrintFrame(int frame_id) {
	if (frame_id < 0 || frame_id >= DEFBUFSIZE) return;
	BCB* cb = frame2bcbTable[frame_id];
	printf("frame=%d page=%d count=%d dirty=%d\n", frame_id,
		frame2pageTable[frame_id],
		cb ? cb->count : 0,
		cb ? cb->dirty : 0);
}

void BMgr::ClearBuffer() {
    for (int i = 0; i < DEFBUFSIZE; ++i) {
        BCB* curr = page2bcbTable[i];
        while (curr) {
            BCB* next = curr->next;
            delete curr;
            curr = next;
        }
        page2bcbTable[i] = nullptr;
    }

    for (int i = 0; i < DEFBUFSIZE; ++i) {
        frame2pageTable[i] = -1;
        frame2bcbTable[i] = nullptr;
        lruIter[i] = lruList.end();
    }

    lruList.clear();
    clockHand = 0;
    totalRequests = 0;
    hitCount = 0;
}

long long BMgr::GetTotalRequests() {
    return totalRequests;
}

long long BMgr::GetHitCount() {
    return hitCount;
}



void BMgr::InsertLRU(int frame_id) {
    if (frame_id < 0 || frame_id >= DEFBUFSIZE) return;
    // 如果已经在链表中，先移除
    if (lruIter[frame_id] != lruList.end()) {
        lruList.erase(lruIter[frame_id]);
    }
    lruList.push_front(frame_id);
    lruIter[frame_id] = lruList.begin();
}


void BMgr::RemoveLRU(int frame_id) {
    if (frame_id < 0 || frame_id >= DEFBUFSIZE) return;
    if (lruIter[frame_id] == lruList.end()) return; // 不在链表中
    lruList.erase(lruIter[frame_id]);
    lruIter[frame_id] = lruList.end();
}