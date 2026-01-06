#include "header.h"
#include <cstring>

// 数据存储管理器

DSMgr::DSMgr() : currFile(nullptr), numPages(0), ioCount(0), numReads(0), numWrites(0) {
    for (int i = 0; i < MAXPAGES; ++i) pages[i] = 0;
}

int DSMgr::OpenFile(string filename) {
    // if (currFile) {
    //     fclose(currFile);
    //     currFile = nullptr;
    // }
    // currFile = fopen(filename.c_str(), "r+b");
    // if (currFile) {
    //     // 计算文件大小并更新 numPages
    //     fseek(currFile, 0, SEEK_END);
    //     long fileSize = ftell(currFile);
    //     numPages = fileSize / FRAMESIZE;
    //     fseek(currFile, 0, SEEK_SET); // 回到开头
    // }
    // if (!currFile) {
    //     currFile = fopen(filename.c_str(), "w+b");
    //     if (!currFile) return -1;
    // }
    currFile = fopen(filename.c_str(), "w+b");
    return 0;
}

int DSMgr::CloseFile() {
    if (!currFile) return 0;
    int rc = fclose(currFile);
    currFile = nullptr;
    return rc == 0 ? 0 : -1;
}

bFrame DSMgr::ReadPage(int page_id) {  // 从磁盘读取页面内容到缓冲区帧
    bFrame frame;
    if (!currFile || page_id < 0 || page_id >= MAXPAGES) {
        std::memset(frame.field, 0, FRAMESIZE);
        return frame;
    }
    ioCount++;
    numReads++;
    long offset = static_cast<long>(page_id) * FRAMESIZE;
    if (fseek(currFile, offset, SEEK_SET) != 0) {
        std::memset(frame.field, 0, FRAMESIZE);
        return frame;
    }
    size_t read = fread(frame.field, 1, FRAMESIZE, currFile);
    if (read != FRAMESIZE) {
        std::memset(frame.field + read, 0, FRAMESIZE - read);
    }
    return frame;
}

int DSMgr::WritePage(int page_id, const bFrame& frm) {
    if (!currFile || page_id < 0 || page_id >= MAXPAGES) return -1;
    ioCount++;
    numWrites++;
    long offset = static_cast<long>(page_id) * FRAMESIZE;
    if (fseek(currFile, offset, SEEK_SET) != 0) return -1;
    size_t written = fwrite(frm.field, 1, FRAMESIZE, currFile);
    fflush(currFile);
    return written == FRAMESIZE ? static_cast<int>(written) : -1;
}

int DSMgr::Seek(int offset, int pos) {
    if (!currFile) return -1;
    return fseek(currFile, offset, pos);
}

FILE* DSMgr::GetFile() {
    return currFile;
}

void DSMgr::IncNumPages() {
    ++numPages;
}

int DSMgr::GetNumPages() {
    return numPages;
}

void DSMgr::SetUse(int page_id, int use_bit) { //标记页是否被使用
    if (page_id < 0 || page_id >= MAXPAGES) return;
    pages[page_id] = (use_bit != 0) ? 1 : 0;
}

int DSMgr::GetUse(int page_id) {
    if (page_id < 0 || page_id >= MAXPAGES) return -1;
    return pages[page_id];
}

long long DSMgr::GetIOCount() {
    return ioCount;
}

long long DSMgr::GetNumReads() {
    return numReads;
}

long long DSMgr::GetNumWrites() {
    return numWrites;
}

void DSMgr::ResetIOCount() {
    ioCount = 0;
    numReads = 0;
    numWrites = 0;
}



