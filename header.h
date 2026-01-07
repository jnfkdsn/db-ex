#ifndef HEADER_H
#define HEADER_H

#include <cstdio>
#include <string>
#include <utility>
#include <list>
#include <unordered_map>
#include <atomic>
#include <mingw.mutex.h>

using std::string;


#define FRAMESIZE 4096   //帧大小4KB 帧大小=页面大小
#define DEFBUFSIZE 1024 //缓冲区大小1024帧
#define MAXPAGES 50000  // 最大页数


struct bFrame {
    char field[FRAMESIZE];
}; // 缓冲区帧结构体

extern bFrame buf[DEFBUFSIZE]; // 缓冲区帧数组

enum AlgorithmType { LRU, CLOCK, LRU2, LIRS, ARC };

// Buffer Control Block (BCB) 
struct BCB {
    BCB();
    int page_id;
    int frame_id;
    std::atomic<int> latch;
    int count;
    int dirty;
    BCB* next;
    int ref_bit;
}; 

// 数据存储管理器
class DSMgr {
public:
    DSMgr();
    int OpenFile(string filename);
    int CloseFile();
    bFrame ReadPage(int page_id);
    int WritePage(int page_id, const bFrame& frm);
    int Seek(int offset, int pos);
    FILE* GetFile();
    void IncNumPages();
    int GetNumPages();
    void SetUse(int index, int use_bit);
    int GetUse(int index);
private:
    FILE* currFile;
    std::atomic<int> numPages;
    int pages[MAXPAGES];
};

class BMgr {
public:
    BMgr(DSMgr* dsmgr, AlgorithmType algorithmType);
    int FixPage(int page_id, int prot);
    std::pair<int, int> FixNewPage();
    int UnfixPage(int page_id);
    int NumFreeFrames();
    int SelectVictimLRU();
    int SelectVictimLRU2();
    int SelectVictimCLOCK();
    int SelectVictim();
    int Hash(int page_id);
    void RemoveBCB(BCB* ptr, int page_id);
    void SetDirty(int frame_id);
    void UnsetDirty(int frame_id);
    void WriteDirtys();
    void PrintFrame(int frame_id);
    void ClearBuffer();
    int AllocFreeFrame();
    long long GetTotalRequests();
    long long GetHitCount();
    void SetThreadDSMgr(DSMgr* ds); // 绑定当前线程的独立 DSMgr 句柄
    bool try_lock(std::atomic<int>& latch);
    void unlock(std::atomic<int>& latch) ;
    BCB* FindBCBByPage(int page_id);
    long long GetIOCount();
    long long GetNumReads();
    long long GetNumWrites();
    
private:
    DSMgr* dsMgr;
    int clockHand;
    std::atomic<long long> totalRequests;
    std::atomic<long long> hitCount;
    std::atomic<int> replaceLatch; // 全局替换锁，保护SelectVictim/淘汰
    std::atomic<int> structLatch;  // LRU 结构锁，保护哈希表和 LRU 列表
    std::atomic<long long> ioCount;
    std::atomic<long long> numReads;
    std::atomic<long long> numWrites;
    static thread_local DSMgr* tlsDsMgr; // 线程私有 DSMgr 句柄
    AlgorithmType algorithmType;
    BCB* page2bcbTable[DEFBUFSIZE]; // page_id -> BCB，使用链表（BCB 的 next 指针）解决哈希冲突。
    int frame2pageTable[DEFBUFSIZE]; // frame_id -> page_id 快速知道该帧目前装载的页号
    BCB* frame2bcbTable[DEFBUFSIZE]; // frame_id -> BCB 指针，快速通过帧号找到对应的 BCB
    std::list<int> lruList; // 使用 STL 列表维护 LRU 顺序
    std::list<int>::iterator lruIter[DEFBUFSIZE]; // lruIter[frame_id] 表示第 frame_id 个缓冲帧在 lruList 中的位置（迭代器）。
    std::list<int> historyList; // 只访问过一次
    std::list<int> cacheList;   // 访问过两次及以上
    std::unordered_map<int, std::list<int>::iterator> historyIter;
    std::unordered_map<int, std::list<int>::iterator> cacheIter;
    void AttachPageToFrame(int page_id, int frame_id);
    void InsertLRU(int frame_id);
    void RemoveLRU(int frame_id);
    DSMgr* CurrentDSMgr(); // 获取当前线程 DSMgr（无则回退默认）
};

#endif // HEADER_H

