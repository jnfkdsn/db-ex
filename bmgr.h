#ifndef BMGR_H
#define BMGR_H

#include "header.h"
#include "dsmgr.h"
#include <fstream>
#include <cstring>
#include <list>
#include <unordered_map>
using namespace std;



// 缓冲控制块（BCB）
struct BCB {
    int page_id;    // 对应页面ID
    int frame_id;   // 对应帧ID
    int latch;      // 锁（0=未锁定，1=锁定）
    int count;      // 固定计数（fix_count）
    int dirty;      // 脏位（0=干净，1=脏）
    BCB* next;      // 哈希表溢出链指针
    list<int>::iterator lru_it;  // LRU链表迭代器

    BCB() : page_id(-1), frame_id(-1), latch(0), count(0), dirty(0), next(nullptr) {}
};




class BMgr {
private:
    DSMgr dsMgr;                // 数据存储管理器实例
    bFrame buf[DEFBUFSIZE];     // 缓冲区（帧数组）
    BCB* ptof[DEFBUFSIZE];      // 哈希表：页号→BCB（桶数组）
    int ftop[DEFBUFSIZE];       // 哈希表：帧号→页号（快速反向查找）
    list<int> lru_list;         // LRU链表（存储帧ID，队首=最近最少使用）
    int free_frames;            // 空闲帧数量

public:
    BMgr() {
        free_frames = DEFBUFSIZE;
        memset(ftop, -1, sizeof(ftop));  // 帧号→页号初始化为-1（未分配）
        for (int i = 0; i < DEFBUFSIZE; ++i) ptof[i] = nullptr;  // 哈希表初始化
    }
    DSMgr& GetDSMgr() { return dsMgr; }
    BCB** GetPtof() { return ptof; }
    
    // 固定页面（加载到缓冲区）
    int FixPage(int page_id, int prot) {
        int bucket = Hash(page_id);
        BCB* bcb = ptof[bucket];

        // 1. 检查页面是否已在缓冲区
        while (bcb) {
            if (bcb->page_id == page_id) {
                // 更新LRU链表（移到队尾=最近使用）
                lru_list.erase(bcb->lru_it);
                bcb->lru_it = lru_list.insert(lru_list.end(), bcb->frame_id);
                bcb->count++;  // 递增固定计数
                return bcb->frame_id;
            }
            bcb = bcb->next;
        }

        // 2. 页面不在缓冲区，需要加载
        int frid;
        if (free_frames > 0) {
            // 有空闲帧，分配第一个空闲帧
            for (frid = 0; frid < DEFBUFSIZE; ++frid) {
                if (ftop[frid] == -1) break;
            }
            free_frames--;
        } else {
            // 无空闲帧，选择牺牲帧
            frid = SelectVictim();
            if (frid == -1) return -1;  // 无可用帧

            // 若牺牲帧是脏页，写入磁盘
            int victim_page = ftop[frid];
            BCB* victim_bcb = ptof[Hash(victim_page)];
            while (victim_bcb && victim_bcb->page_id != victim_page) victim_bcb = victim_bcb->next;
            if (victim_bcb && victim_bcb->dirty == 1) {
                dsMgr.WritePage(victim_page, buf[frid]);
            }

            // 移除牺牲帧的BCB和映射
            RemoveBCB(victim_bcb, victim_page);
            ftop[frid] = -1;
        }

        // 3. 从磁盘读取页面到帧
        bFrame frm = dsMgr.ReadPage(page_id);
        memcpy(buf[frid].field, frm.field, FRAMESIZE);

        // 4. 创建新BCB并插入哈希表
        BCB* new_bcb = new BCB();
        new_bcb->page_id = page_id;
        new_bcb->frame_id = frid;
        new_bcb->count = 1;
        new_bcb->lru_it = lru_list.insert(lru_list.end(), frid);
        new_bcb->next = ptof[bucket];
        ptof[bucket] = new_bcb;

        // 5. 更新帧号→页号映射
        ftop[frid] = page_id;

        return frid;
    }

    // 分配新页面（用于插入、索引分裂等）
    pair<int, int> FixNewPage() {  // 返回 (page_id, frame_id)
        // 1. 查找未使用的页面（use_bit=0）
        int page_id = -1;
        for (int i = 0; i < MAXPAGES; ++i) {
            if (dsMgr.GetUse(i) == 0) {
                page_id = i;
                break;
            }
        }
        // 2. 无未使用页面，分配新页面
        if (page_id == -1) {
            page_id = dsMgr.GetNumPages();
            if (page_id >= MAXPAGES) return {-1, -1};  // 超出最大页面数
            dsMgr.IncNumPages();
        }
        dsMgr.SetUse(page_id, 1);  // 标记为已使用

        // 3. 固定新页面到缓冲区
        int frid = FixPage(page_id, 1);  // prot=1表示可写
        return {page_id, frid};
    }

    // 解除页面固定
    int UnfixPage(int page_id) {
        int bucket = Hash(page_id);
        BCB* bcb = ptof[bucket];

        while (bcb && bcb->page_id != page_id) bcb = bcb->next;
        if (!bcb) return -1;  // 页面不在缓冲区

        bcb->count--;  // 递减固定计数
        if (bcb->count == 0) {
            bcb->latch = 0;  // 解锁，允许被置换
        }
        return bcb->frame_id;
    }

    // 获取空闲帧数量
    int NumFreeFrames() { return free_frames; }

    // 设置脏位
    void SetDirty(int frame_id) {
        if (frame_id < 0 || frame_id >= DEFBUFSIZE || ftop[frame_id] == -1) return;
        int page_id = ftop[frame_id];
        BCB* bcb = ptof[Hash(page_id)];
        while (bcb && bcb->page_id != page_id) bcb = bcb->next;
        if (bcb) bcb->dirty = 1;
    }

    // 关闭缓冲管理器（写入脏页）
    void Close() {
        WriteDirtys();
        dsMgr.CloseFile();
    }

// 哈希函数：H(page_id) = page_id % 缓冲区大小
    int Hash(int page_id) { return page_id % DEFBUFSIZE; }

    // 选择牺牲帧（LRU算法）
    int SelectVictim() {
        // 从LRU队首查找未锁定且fix_count=0的帧
        for (auto it = lru_list.begin(); it != lru_list.end(); ++it) {
            int frid = *it;
            BCB* bcb = ptof[Hash(ftop[frid])];
            // 遍历哈希桶找到对应BCB
            while (bcb && bcb->frame_id != frid) bcb = bcb->next;
            if (bcb && bcb->latch == 0 && bcb->count == 0) {
                lru_list.erase(it);  // 从LRU链表移除
                return frid;
            }
        }
        return -1;  // 无可用牺牲帧（理论上不会触发）
    }

    // 移除BCB（从哈希表）
    void RemoveBCB(BCB* ptr, int page_id) {
        int bucket = Hash(page_id);
        BCB* prev = nullptr;
        BCB* curr = ptof[bucket];
        while (curr && curr != ptr) {
            prev = curr;
            curr = curr->next;
        }
        if (curr) {
            if (prev) prev->next = curr->next;
            else ptof[bucket] = curr->next;
            delete curr;  // 释放BCB内存
        }
    }

    // 写入所有脏页到磁盘
    void WriteDirtys() {
        for (int frid = 0; frid < DEFBUFSIZE; ++frid) {
            if (ftop[frid] != -1) {  // 帧已分配
                int page_id = ftop[frid];
                BCB* bcb = ptof[Hash(page_id)];
                while (bcb && bcb->page_id != page_id) bcb = bcb->next;
                if (bcb && bcb->dirty == 1) {
                    dsMgr.WritePage(page_id, buf[frid]);  // 写入脏页
                    bcb->dirty = 0;  // 重置脏位
                }
            }
        }
    }




};

#endif // BMGR_H