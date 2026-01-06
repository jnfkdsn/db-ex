#ifndef HEADER_H
#define HEADER_H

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
    int latch;
    int count;
    int dirty;
    BCB* next;
    int ref_bit;
    long long lastAccess[2]; // lastAccess[0]: 最新访问的序号，lastAccess[1]: 上一次访问的序号
}; 

#include <cstdio>
#include <string>
#include <utility>
#include <list>
using std::string;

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
    long long GetIOCount();
    long long GetNumReads();
    long long GetNumWrites();
    void ResetIOCount();
private:
    FILE* currFile;
    int numPages;
    int pages[MAXPAGES];
    long long ioCount;
    long long numReads;
    long long numWrites;
};

class BMgr {
public:
    BMgr(DSMgr* dsmgr, AlgorithmType algorithmType);
    // 接口函数
    int FixPage(int page_id, int prot);
    std::pair<int, int> FixNewPage();
    int UnfixPage(int page_id);
    int NumFreeFrames();
    // 内部函数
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
private:
    DSMgr* dsMgr;
    int clockHand;
    long long totalRequests;
    long long hitCount;
    AlgorithmType algorithmType;
    BCB* page2bcbTable[DEFBUFSIZE]; // page_id -> BCB，使用链表（BCB 的 next 指针）解决哈希冲突。
    int frame2pageTable[DEFBUFSIZE]; // frame_id -> page_id 快速知道该帧目前装载的页号
    BCB* frame2bcbTable[DEFBUFSIZE]; // frame_id -> BCB 指针，快速通过帧号找到对应的 BCB
    std::list<int> lruList; // 使用 STL 列表维护 LRU 顺序
    std::list<int>::iterator lruIter[DEFBUFSIZE]; // lruIter[frame_id] 表示第 frame_id 个缓冲帧在 lruList 中的位置（迭代器）。
    void AttachPageToFrame(int page_id, int frame_id);
    BCB* FindBCBByPage(int page_id);
    void InsertLRU(int frame_id);
    void RemoveLRU(int frame_id);
};

#endif // HEADER_H

