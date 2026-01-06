#include "header.h"

bFrame buf[DEFBUFSIZE];

// BCB 构造函数实现
BCB::BCB() 
    : page_id(-1), frame_id(-1), latch(0), count(0), dirty(0), next(nullptr), ref_bit(0)
{
    lastAccess[0] = 0;
    lastAccess[1] = 0;
}

BMgr::BMgr(DSMgr* dsmgr, AlgorithmType algorithmType)
     : dsMgr(dsmgr), clockHand(0), totalRequests(0), 
    hitCount(0), algorithmType(algorithmType) {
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
    if(cursor) {
        hitCount++;
        cursor->count += 1;
        switch (algorithmType) {
            case LRU: 
                InsertLRU(cursor->frame_id);
                break;
            case CLOCK: 
                cursor->ref_bit = 1; 
                break;
            case LRU2:
                cursor->lastAccess[1] = cursor->lastAccess[0];
                cursor->lastAccess[0] = totalRequests;
                break;
            default:
                break;
        }
        return cursor->frame_id;
    }
	//todo
    int target_frame = AllocFreeFrame();
    if (target_frame == -1) {
        target_frame = SelectVictim();
        if (target_frame == -1) {
            printf("cannot select victim\n");
            return -1;
        }
        int evicted_page = frame2pageTable[target_frame];
        if (evicted_page != -1) RemoveBCB(nullptr, evicted_page);
    }

    AttachPageToFrame(page_id, target_frame);
    buf[target_frame] = dsMgr->ReadPage(page_id);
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
    switch (algorithmType) {
        case LRU:
            newEntry->next = page2bcbTable[bucket];
            page2bcbTable[bucket] = newEntry;
            frame2bcbTable[frame_id] = newEntry;
            InsertLRU(frame_id);
            break;
        case CLOCK:
            newEntry->ref_bit = 1; // 新页引用位设为 1
            newEntry->next = page2bcbTable[bucket];
            page2bcbTable[bucket] = newEntry;
            frame2bcbTable[frame_id] = newEntry;
            break;
        case LRU2:
            newEntry->lastAccess[0] = totalRequests;
            newEntry->lastAccess[1] = 0;
            newEntry->next = page2bcbTable[bucket];
            page2bcbTable[bucket] = newEntry;
            frame2bcbTable[frame_id] = newEntry;
            break;
        default:
            break;
    }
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
            target->latch = 0; 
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

int BMgr::SelectVictimLRU() {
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

int BMgr::SelectVictimCLOCK() {
    int scanned = 0;
    while (scanned <= DEFBUFSIZE) {
        BCB* cb = frame2bcbTable[clockHand];
        if (cb) {
            if (cb->ref_bit == 0 && cb->count == 0) { //&& cb->count == 0
                int victim = clockHand;
                clockHand = (clockHand + 1) % DEFBUFSIZE;
                return victim;
            } else {
                cb->ref_bit = 0; // 清除引用位
            }
        }
        clockHand = (clockHand + 1) % DEFBUFSIZE;
        scanned++;
    }
    return -1; // 所有页都被固定
}

int BMgr::SelectVictimLRU2() {
    int victim_once = -1;
    long long minOnce = LLONG_MAX;
    int victim_twice = -1;
    long long minSecond = LLONG_MAX;
    for (int i = 0; i < DEFBUFSIZE; ++i) {
        BCB* cb = frame2bcbTable[i];
        if (cb && cb->count == 0) {
            if (cb->lastAccess[1] == 0) { // 只被访问过一次
                if (cb->lastAccess[0] < minOnce) {
                    minOnce = cb->lastAccess[0];
                    victim_once = i;
                }
            } else {
                if (cb->lastAccess[1] < minSecond) {
                    minSecond = cb->lastAccess[1];
                    victim_twice = i;
                }
            }
        }
    }
    if (victim_once != -1) return victim_once;
    return victim_twice;
}

int BMgr::SelectVictim() {
    switch (algorithmType) {
        case LRU:
            return SelectVictimLRU();
        case CLOCK:
            return SelectVictimCLOCK();
        case LRU2:
            return SelectVictimLRU2();
        default:
            return -1;
    }
}

int BMgr::Hash(int page_id) {
	return page_id % DEFBUFSIZE;
}

void BMgr::RemoveBCB(BCB* /*ptr*/, int page_id) {
	int bucket = Hash(page_id);
	BCB** prev = &page2bcbTable[bucket];
	while (*prev) {
		if ((*prev)->page_id == page_id) {
			BCB* toDelete = *prev;
			*prev = (*prev)->next;
			int frame_id = toDelete->frame_id;
			if (frame_id >= 0 && frame_id < DEFBUFSIZE) {
				if (toDelete->dirty && dsMgr) {
					dsMgr->WritePage(toDelete->page_id, buf[frame_id]);
				}
				frame2pageTable[frame_id] = -1;
				frame2bcbTable[frame_id] = nullptr;
				RemoveLRU(frame_id);
			}
			delete toDelete;
			return;
		}
		prev = &(*prev)->next;
	}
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
    if (algorithmType != LRU) return; // 仅 LRU 算法维护链表
    lruList.erase(lruIter[frame_id]);
    lruIter[frame_id] = lruList.end();
}