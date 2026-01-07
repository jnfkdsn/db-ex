#include "header.h"

bFrame buf[DEFBUFSIZE];
thread_local DSMgr* BMgr::tlsDsMgr = nullptr;

// BCB 构造函数实现
BCB::BCB() 
    : page_id(-1), frame_id(-1), latch(0), count(0), dirty(0), next(nullptr), ref_bit(0) {}

BMgr::BMgr(DSMgr* dsmgr, AlgorithmType algorithmType)
     : dsMgr(dsmgr), clockHand(0), totalRequests(0), 
    hitCount(0), replaceLatch(0), structLatch(0), algorithmType(algorithmType), ioCount(0), numReads(0), numWrites(0) {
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

int BMgr::FixPage(int page_id, int prot) { 
    totalRequests++;
    BCB* cursor = nullptr;
    if (algorithmType == LRU) {
        while (true) {
            while (!try_lock(structLatch)) {} // 保护 LRU 结构
            cursor = FindBCBByPage(page_id);
            if (cursor) {
                if (!try_lock(cursor->latch)) {
                    unlock(structLatch);
                    continue; // 重试直到拿到该 BCB 锁
                }
                hitCount++;
                cursor->count += 1;
                InsertLRU(cursor->frame_id);
                unlock(cursor->latch);
                unlock(structLatch);
                return cursor->frame_id;
            }

            int target_frame = AllocFreeFrame();
            if (target_frame == -1) {
                while (!try_lock(replaceLatch)) {} // 全局淘汰锁
                target_frame = SelectVictim();
                if (target_frame == -1) {
                    unlock(replaceLatch);
                    unlock(structLatch);
                    printf("cannot select victim\n");
                    return -1;
                }
                int evicted_page = frame2pageTable[target_frame];
                if (evicted_page != -1) RemoveBCB(nullptr, evicted_page);
                AttachPageToFrame(page_id, target_frame);
                unlock(structLatch);
                unlock(replaceLatch);
            } else {
                AttachPageToFrame(page_id, target_frame);
                unlock(structLatch);
            }

            buf[target_frame] = CurrentDSMgr()->ReadPage(page_id);
            ioCount++;
            numReads++;
            return target_frame;
        }
    }

    // CLOCK 并发分支
    if (algorithmType == CLOCK) {
        while (true) {
            // 1. 先不加全局锁查找BCB
            cursor = FindBCBByPage(page_id);
            if (cursor) {
                // 命中：只需BCB latch保护ref_bit，不碰全局结构
                while (!try_lock(cursor->latch)) {}
                if (cursor->page_id == page_id) {
                    hitCount++;
                    cursor->count += 1;
                    cursor->ref_bit = 1; 
                    unlock(cursor->latch);
                    return cursor->frame_id;
                }
                unlock(cursor->latch);
                continue; 
            }

            // 2. 未命中：需要加structLatch保护哈希表插入
            while (!try_lock(structLatch)) {}
            cursor = FindBCBByPage(page_id);
            if (cursor) {
                unlock(structLatch);
                continue; 
            }
            int target_frame = AllocFreeFrame();
            if (target_frame == -1) {
                // 需要淘汰：加replaceLatch保护clockHand和淘汰流程
                while (!try_lock(replaceLatch)) {}
                target_frame = SelectVictim();
                if (target_frame == -1) {
                    unlock(replaceLatch);
                    unlock(structLatch);
                    printf("cannot select victim\n");
                    return -1;
                }
                int evicted_page = frame2pageTable[target_frame];
                if (evicted_page != -1) RemoveBCB(nullptr, evicted_page);
                AttachPageToFrame(page_id, target_frame);
                unlock(structLatch);
                unlock(replaceLatch);
            } else {
                AttachPageToFrame(page_id, target_frame);
                unlock(structLatch);
            }

            buf[target_frame] = CurrentDSMgr()->ReadPage(page_id);
            ioCount++;
            numReads++;
            return target_frame;
        }
    }

    // LRU2 
    cursor = FindBCBByPage(page_id); 
    if(cursor) {
        hitCount++;
        cursor->count += 1;
        switch (algorithmType) {
            case LRU2:
                if (cacheIter.count(cursor->frame_id)) {
                    // 已在活跃列表，移到头部
                    cacheList.erase(cacheIter[cursor->frame_id]);
                    cacheList.push_front(cursor->frame_id);
                    cacheIter[cursor->frame_id] = cacheList.begin();
                } else if (historyIter.count(cursor->frame_id)) {
                    // 从历史列表移到活跃列表
                    historyList.erase(historyIter[cursor->frame_id]);
                    historyIter.erase(cursor->frame_id);
                    cacheList.push_front(cursor->frame_id);
                    cacheIter[cursor->frame_id] = cacheList.begin();
                }
                break;
            default:
                break;
        }
        return cursor->frame_id;
    }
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
    
    buf[target_frame] = CurrentDSMgr()->ReadPage(page_id);
    ioCount++;
    numReads++;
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
            // 新页加入历史列表
            historyList.push_front(frame_id);
            historyIter[frame_id] = historyList.begin();
            newEntry->next = page2bcbTable[bucket];
            page2bcbTable[bucket] = newEntry;
            frame2bcbTable[frame_id] = newEntry;
            break;
        default:
            break;
    }
}

std::pair<int, int> BMgr::FixNewPage() { 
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
    if (!target) return -1;
    while (!try_lock(target->latch)) {} 
    int frame = target->frame_id;
    if (target->count > 0) {
        target->count -= 1;
    }
    unlock(target->latch);
    return frame;
}

int BMgr::NumFreeFrames() {
	int cnt = 0;
	for (int i = 0; i < DEFBUFSIZE; ++i) {
		if (frame2pageTable[i] == -1) ++cnt;
	}
	return cnt;
}

int BMgr::SelectVictimLRU() {
    for (auto rit = lruList.rbegin(); rit != lruList.rend(); ++rit) {
        int fr = *rit;
        BCB* cb = frame2bcbTable[fr];
        if (!cb) continue;
        if (!try_lock(cb->latch)) continue;
        if (cb->count == 0) {
            unlock(cb->latch);
            return fr;
        }
        unlock(cb->latch);
    }
    return -1; // 所有页都被固定
}

int BMgr::SelectVictimCLOCK() {
    // 调用时已持有 replaceLatch
    int scanned = 0;
    while (scanned <= DEFBUFSIZE) {
        BCB* cb = frame2bcbTable[clockHand];
        if (cb) {
            if (try_lock(cb->latch)) {
                if (cb->ref_bit == 0 && cb->count == 0) {
                    int victim = clockHand;
                    clockHand = (clockHand + 1) % DEFBUFSIZE;
                    unlock(cb->latch);
                    return victim;
                } else {
                    cb->ref_bit = 0; // 清除引用位
                }
                unlock(cb->latch);
            }
        }
        clockHand = (clockHand + 1) % DEFBUFSIZE;
        scanned++;
    }
    return -1; // 所有页都被固定
}

int BMgr::SelectVictimLRU2() {
    // 优先淘汰历史列表尾部
    if (!historyList.empty()) {
        int victim = historyList.back();
        historyList.pop_back();
        historyIter.erase(victim);
        return victim;
    }
    // 历史列表为空，淘汰活跃列表尾部
    if (!cacheList.empty()) {
        int victim = cacheList.back();
        cacheList.pop_back();
        cacheIter.erase(victim);
        return victim;
    }
    return -1;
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

void BMgr::RemoveBCB(BCB* ptr, int page_id) {
    int bucket = Hash(page_id);
    BCB** prev = &page2bcbTable[bucket];
    while (*prev) {
        if ((*prev)->page_id == page_id) {
            BCB* toDelete = *prev;
            *prev = (*prev)->next;
            int frame_id = toDelete->frame_id;
            if (frame_id >= 0 && frame_id < DEFBUFSIZE) {
                if (toDelete->dirty && CurrentDSMgr()) {
                    CurrentDSMgr()->WritePage(toDelete->page_id, buf[frame_id]);
                    ioCount++;
                    numWrites++;
                }
                frame2pageTable[frame_id] = -1;
                frame2bcbTable[frame_id] = nullptr;
                RemoveLRU(frame_id);
                if(algorithmType == LRU2) {
                    historyIter.erase(frame_id);
                    cacheIter.erase(frame_id);
                    historyList.remove(frame_id);
                    cacheList.remove(frame_id);
                }
            }
            delete toDelete;
            return;
        }
        prev = &(*prev)->next;
    }
}

void BMgr::SetDirty(int frame_id) {
    BCB* target = frame2bcbTable[frame_id];
    if (!target) return;
    while (!try_lock(target->latch)) {} // 自旋获取对应 BCB 锁
    target->dirty = 1;
    unlock(target->latch);
}

void BMgr::UnsetDirty(int frame_id) {
    BCB* target = frame2bcbTable[frame_id];
    if (!target) return;
    while (!try_lock(target->latch)) {}
    target->dirty = 0;
    unlock(target->latch);
}

void BMgr::WriteDirtys() {
	for (int i = 0; i < DEFBUFSIZE; ++i) {
		if (frame2pageTable[i] == -1) continue;
		BCB* cb = frame2bcbTable[i];
        if (cb && cb->dirty) {
            if (CurrentDSMgr()) {
                CurrentDSMgr()->WritePage(cb->page_id, buf[i]);
                ioCount++;
                numWrites++;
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
    ioCount = 0;
    numReads = 0;
    numWrites = 0;
    historyList.clear();
    cacheList.clear();
    historyIter.clear();
    cacheIter.clear();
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

bool BMgr::try_lock(std::atomic<int>& latch) {
    int expected = 0;
    return latch.compare_exchange_weak(expected, 1);
}
void BMgr::unlock(std::atomic<int>& latch) {
    latch.store(0);
}


long long BMgr::GetIOCount() {
    return ioCount;
}

long long BMgr::GetNumReads() {
    return numReads;
}

long long BMgr::GetNumWrites() {
    return numWrites;
}

void BMgr::SetThreadDSMgr(DSMgr* ds) {
    tlsDsMgr = ds;
}

DSMgr* BMgr::CurrentDSMgr() {
    return tlsDsMgr ? tlsDsMgr : dsMgr;
}
