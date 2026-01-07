# 实验报告

## 一. 设计结果
### 1. DSMgr（数据存储管理器）
- 负责磁盘页的读写、文件句柄管理、页数元数据维护；接口包含 `OpenFile/CloseFile/ReadPage/WritePage/GetNumPages/IncNumPages` 等。

### 2. BMgr（缓冲管理器）
- 核心数据：维护totalRequests总请求数，hitCount总命中数和ioCount总io;
维护三个哈希表page2bcbTable, page_id -> BCB，使用链表解决哈希冲突;frame2pageTable, frame_id -> page_id;frame2bcbTable, frame_id -> BCB （setDirty等函数可以快速通过帧号找到对应的 BCB而不用再使用链表搜索）。主要接口包含`FixPage/FixNewPage/UnfixPage/SelectVictim/RemoveBCB/SetDirty/UnsetDirty/WriteDirtys`


## 二. 实现结果
### 1.BMgr和LRU算法
使用list作为LRU链表，并维护lruIter作为frameid到LRU链表迭代器的映射避免每次查找时只能顺序访问链表

- fixpage首先根据页号找到对应的BCB，如果能找到说明命中缓存则将其重新插入到表头，如果未找到且缓冲区未满则分配新的缓冲区，如果已满则按照SelectVictim取队尾元素调用removebcb淘汰，再将其插入，然后调用dsmgr取读取页面
```c++
int BMgr::FixPage(int page_id, int prot) { 
	totalRequests++;
	BCB* cursor = FindBCBByPage(page_id); // 查找是否已在缓冲区
    if(cursor) {
        hitCount++;
        cursor->count += 1;
        switch (algorithmType) {
            case LRU: 
                InsertLRU(cursor->frame_id);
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
    buf[target_frame] = dsMgr->ReadPage(page_id);
    ioCount++;
    numReads++;
    return target_frame;
}
```
- fixnewpage新建并缓冲一个磁盘页，在构建data.dbf文件时将缓冲帧设为dirty，在换出或结束时将其写回到磁盘文件。
```c++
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
```
- attachpagetoframe 为新的缓存帧构建BCB并将其插入到LRU链表
```c++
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
    }
}
```
- unfixpage解除某个页面在缓冲区中的固定状态
```c++
int BMgr::UnfixPage(int page_id) {
    BCB* target = FindBCBByPage(page_id);
    if (!target) return -1;
    int frame = target->frame_id;
    if (target->count > 0) {
        target->count -= 1;
    }
    return frame;
}
```
- selectvictimlru从LRU尾部找到第一个count=0的frame作为换出的帧
```c++
int BMgr::SelectVictimLRU() {
    for (auto rit = lruList.rbegin(); rit != lruList.rend(); ++rit) {
        int fr = *rit;
        BCB* cb = frame2bcbTable[fr];
        if (!cb) continue;
        if (cb->count == 0) {
            return fr;
        }
    }
    return -1; 
}
```
- removebcb 将指定 page_id 的页面从缓冲区移除如果是脏页则写回到磁盘
```c++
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
            }
            delete toDelete;
            return;
        }
        prev = &(*prev)->next;
    }
}

```
- insertlru 先检查frame是不是本来就在lru链表中，如果在就先删除再插入到表头，如果不在就直接插入到表头
- removelru 从lrulist删除对应id的frame 
```c++
void BMgr::InsertLRU(int frame_id) {
    if (frame_id < 0 || frame_id >= DEFBUFSIZE) return;
    if (lruIter[frame_id] != lruList.end()) {
        lruList.erase(lruIter[frame_id]);
    }
    lruList.push_front(frame_id);
    lruIter[frame_id] = lruList.begin();
}
void BMgr::RemoveLRU(int frame_id) {
    if (frame_id < 0 || frame_id >= DEFBUFSIZE) return;
    if (lruIter[frame_id] == lruList.end()) return; 
    if (algorithmType != LRU) return; 
    lruList.erase(lruIter[frame_id]);
    lruIter[frame_id] = lruList.end();
}
```

### 2.CLOCK和LRU2算法
#### 2.1CLOCK
在BCB结构体增加ref_bit位判断是否最近被访问
在BMgr中增加clockHand指向当前扫描的缓冲帧索引，循环遍历所有帧。
在fixpage时clock算法将命中的页或插入的新页的refbit设为1，
淘汰流程：从clockHand指向的帧开始，循环扫描整个缓冲区如果refbit=0则清除，如果refbit=1则设为0
```c++
int BMgr::SelectVictimCLOCK() {
    int scanned = 0;
    while (scanned <= DEFBUFSIZE) {
        BCB* cb = frame2bcbTable[clockHand];
        if (cb) {
            if (cb->ref_bit == 0 && cb->count == 0) { 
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
    return -1; 
}
```
#### 2.2LRU2
在BMgr中维护historyList：记录只被访问过一次的帧，和cacheList：记录被访问过两次及以上的帧。
fixpage：命中时如果frame在catchlist，其移到 cacheList 头部；如果frame在historyList，插入到 cacheList 头部。如果是插入新页则加入到historylist头部
```c++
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
```
淘汰流程：优先淘汰 historyList 尾部的帧,如果historyList为空，则淘汰 cacheList 尾部的帧
```c++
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
```

### 3.并发控制
#### 3.1对LRU算法实现并发控制
实现流程：
- 线程本地DSMgr：每个线程分配独立的DSMgr实例，避免FILE*句柄的跨线程竞争，所有磁盘IO都通过当前线程的 DSMgr 完成。
```c++
void worker(BMgr* bMgr, DSMgr* ds, const std::vector<std::pair<int, int>>& access, int start, int end) {
    bMgr->SetThreadDSMgr(ds);
    for (int i = start; i < end; ++i) {
        int op = access[i].first;
        int page_id = access[i].second;
        int frame_id = bMgr->FixPage(page_id, 0);
        if (op == 1) bMgr->SetDirty(frame_id);
        bMgr->UnfixPage(page_id);
    }
    if (ds) ds->CloseFile();
}
```

- 使用BCB结构体内部的latch，用于保护 count、dirty等字段，所有对这些字段的修改（如 FixPage 命中、UnfixPage、SetDirty/UnsetDirty）都需先获取该BCB的latch。

- 使用 structLatch保护 page2bcbTable、frame2pageTable、frame2bcbTable 以及LRU链表的一致性。
使用replaceLatch保证同一时刻只有一个线程进行victim选择和淘汰，避免并发驱逐同一帧。

- 所有统计量（ioCount、numReads、numWrites、totalRequests、hitCount）均为 std::atomic 类型，保证多线程下数据准确。
具体实现如下：
- fixpage：首先加全局structLatch保护哈希表查找操作，防止并发删除/插入导致链表不一致，当缓存命中时，先获得BCB latch才能修改count和LRU，InsertLRU操作在两把锁的保护下进行。若没有命中需要淘汰，加replacelatch确保不会多个进程同时淘汰一个帧。
```c++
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
```

UnfixPage、SetDirty/UnsetDirty等函数都需要BCBlatch

#### 3.2CLOCK并发控制
CLOCK相比于LRU，命中时只需BCB latch设置ref_bit，不需要全局锁，但是未命中时仍然需要structLacth保护哈希表，同时淘汰时也需要replaceLatch保护clockHand



## 三. 运行结果
- LRU
```
Total I/Os: 503390
Total Reads: 330435
Total Writes: 172955
Elapsed Time: 3.83995 seconds.
Final Hit Rate: 33.913%
```
- CLOCK
```
Total I/Os: 512353
Total Reads: 335568
Total Writes: 176785
Elapsed Time: 3.80174 seconds.
Final Hit Rate: 32.8864%
```
- LRU2
```
Total I/Os: 420856
Total Reads: 282141
Total Writes: 138715
Elapsed Time: 4.91889 seconds.
Final Hit Rate: 43.5718%
```
对比：
- 命中率：LRU2 > LRU > CLOCK
LRU2通过维护历史列表和活跃列表，能精准区分真正的热点页面，过滤掉一次性访问的页面，因此命中率最高；
LRU简单的最近最少使用策略，但对一次性大量访问的页面缺乏过滤
CLOCK引用位+一次机会机制，部分次热点页面可能被提前置换
- 总IO：LRU2 < LRU < CLOCK
命中率越高IO越少
- 执行时间：LRU ≈ CLOCK < LRU2
LRU2算法复杂度高：需维护两个列表、双重哈希映射，每次命中都要判断所属列表并可能跨列表移动因此执行时间最长，而CLOCK和LRU的执行时间差不多

- LRU thread 4
```
Total I/Os: 503497
Total Reads: 330425
Total Writes: 173072
Elapsed Time: 3.08498 seconds.
Final Hit Rate: 33.915%
```
- CLOCK thread 4
```
Total I/Os: 512469
Total Reads: 335662
Total Writes: 176807
Elapsed Time: 2.94467 seconds.
Final Hit Rate: 32.8676%
```

并发执行时间相对于没有并发均有一定的提升但是性能提升并不大，可能原因是虽然可以多线程并发执行，但structLatch、replaceLatch等全局锁在高并发下频繁被多个线程争用，无论是LRU还是CLOCK，基本上每个线程执行fixpage都要长期获得structLatch保护哈希表，导致程序大部分时间都在串行
