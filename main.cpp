#include "header.h"
#include <iostream>
#include <fstream>
#include <string>
#include <vector>
#include <sstream>
#include <cstring>
#include <chrono>
#include <mingw.thread.h>
#include <atomic>
#include <memory>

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


void InitializeDataFile(const std::string& filename, int num_pages, BMgr& bMgr) {
    std::cout << "Initializing " << num_pages << " pages using FixNewPage..." << std::endl;
    for (int i = 0; i < num_pages; ++i) {
        std::pair<int, int> result = bMgr.FixNewPage();
        int page_id = result.first;
        int frame_id = result.second;
        
        if (frame_id == -1) {
            std::cerr << "Error creating page " << i << std::endl;
            break;
        }
        bMgr.SetDirty(frame_id);
        bMgr.UnfixPage(page_id);
    }
    bMgr.WriteDirtys();
    std::cout << "Initialization complete." << std::endl;
}


int main(int argc, char* argv[]){
    // ...初始化 BMgr、DSMgr、读取 trace 到 all_access...
    const std::string dbFilename = "data.dbf";

    // 1. Setup Managers
    DSMgr dsMgr; // 主句柄用于全局元数据（页数等）
    if (dsMgr.OpenFile(dbFilename) != 0) {
        std::cerr << "Error opening database file." << std::endl;
        return 1;
    }

    AlgorithmType algoType = CLOCK;
    int num_threads = 4; // Default thread count
    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if ((arg == "-a" ) && i + 1 < argc) {
            std::string val = argv[++i];
            if (val == "lru") algoType = LRU;
            else if (val == "clock") algoType = CLOCK;
            else if (val == "lru2") algoType = LRU2;
            // ...其它算法...
        }
        else if ((arg == "-t") && i + 1 < argc) {
            num_threads = std::max(1, std::atoi(argv[++i])); // Clamp to at least 1
        }
    }

    BMgr bMgr(&dsMgr, algoType);

    // 2. Initialize
    InitializeDataFile(dbFilename, MAXPAGES, bMgr);
    
    // 3. Reset Buffer
    bMgr.ClearBuffer();
    
    // 4. Process Trace
    std::ifstream traceFile("data-5w-50w-zipf.txt");
    std::string line;
    int op;
    int page_id;
    char comma;
    long long lineCount = 0;

    std::vector<std::pair<int, int>> all_access; // (op, page_id)
    while (std::getline(traceFile, line)) {
        if (line.empty()) continue;
        std::stringstream ss(line);
        ss >> op >> comma >> page_id;
        all_access.emplace_back(op, page_id - 1); // 存储为 0 基页号
        lineCount++;
        
    }

    int chunk = all_access.size() / num_threads;
    std::vector<std::thread> threads;
    std::vector<std::unique_ptr<DSMgr>> threadDs(num_threads);
    for (int t = 0; t < num_threads; ++t) {
        threadDs[t] = std::make_unique<DSMgr>();
        if (threadDs[t]->OpenFile(dbFilename) != 0) {
            std::cerr << "Error opening database file in thread " << t << std::endl;
            return 1;
        }
    }
    auto start_time = std::chrono::high_resolution_clock::now();
    for (int t = 0; t < num_threads; ++t) {
        int start = t * chunk;
        int end = (t == num_threads - 1) ? all_access.size() : (t + 1) * chunk;
        threads.emplace_back(worker, &bMgr, threadDs[t].get(), std::ref(all_access), start, end);
    }
    for (auto& th : threads) th.join();
    auto end_time = std::chrono::high_resolution_clock::now();
    std::chrono::duration<double> elapsed = end_time - start_time;

    bMgr.WriteDirtys();
    std::cout << "Simulation complete." << std::endl;
    std::cout << "Total I/Os: " << bMgr.GetIOCount() << std::endl;
    std::cout << "Total Reads: " << bMgr.GetNumReads() << std::endl;
    std::cout << "Total Writes: " << bMgr.GetNumWrites() << std::endl;
    std::cout << "Elapsed Time: " << elapsed.count() << " seconds." << std::endl;
    if (bMgr.GetTotalRequests() > 0) {
        double hitRate = (double)bMgr.GetHitCount() / bMgr.GetTotalRequests() * 100.0;
        std::cout << "Final Hit Rate: " << hitRate << "%" << std::endl;
    }

    dsMgr.CloseFile();
    return 0;
}