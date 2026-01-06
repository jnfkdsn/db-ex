#include "header.h"
#include <iostream>
#include <fstream>
#include <string>
#include <vector>
#include <sstream>
#include <cstring>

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

int main() {
    const std::string dbFilename = "data.dbf";
    const int num_pages = 50000;

    // 1. Setup Managers
    DSMgr dsMgr;
    if (dsMgr.OpenFile(dbFilename) != 0) {
        std::cerr << "Error opening database file." << std::endl;
        return 1;
    }

    BMgr bMgr(&dsMgr);

    // 2. Initialize data file using FixNewPage
    InitializeDataFile(dbFilename, num_pages, bMgr);
    
    // 3. Reset Statistics and Buffer for the Trace Experiment
    bMgr.ClearBuffer();
    bMgr.ResetStats();
    dsMgr.ResetIOCount();
    
    // 4. Process Trace
    std::ifstream traceFile("data-5w-50w-zipf.txt");
    if (!traceFile) {
        std::cerr << "Error opening trace file." << std::endl;
        return 1;
    }

    std::string line;
    int op;
    int page_id;
    char comma;
    long long lineCount = 0;

    std::cout << "Starting trace simulation..." << std::endl;
    std::ofstream logFile("hit_results.txt");

    while (std::getline(traceFile, line)) {
        if (line.empty()) continue;
        std::stringstream ss(line);
        ss >> op >> comma >> page_id;

        // Convert 1-based page_id to 0-based
        int target_page = page_id - 1;

        long long prevHitCount = bMgr.GetHitCount();
        int frame_id = bMgr.FixPage(target_page, 0);
        bool isHit = (bMgr.GetHitCount() > prevHitCount);

        if (logFile) {
            //logFile << op << "," << page_id << "," << (isHit ? "HIT" : "MISS") << "\n";
            logFile << frame_id  << "," << page_id << "\n";
        }

        if (op == 1) { // Write
            bMgr.SetDirty(frame_id);
        }

        bMgr.UnfixPage(target_page);
        
        lineCount++;
        if (lineCount % 50000 == 0) {
            std::cout << "Processed " << lineCount << " records..." << std::endl;
            double currentHitRate = (double)bMgr.GetHitCount() / bMgr.GetTotalRequests() * 100.0;
            std::cout << "Current Hit Rate: " << currentHitRate << "%" << std::endl;
        }
    }

    // Flush any remaining dirty pages
    bMgr.WriteDirtys();

    std::cout << "Simulation complete." << std::endl;
    std::cout << "Total I/Os: " << dsMgr.GetIOCount() << std::endl;
    std::cout << "Total Reads: " << dsMgr.GetNumReads() << std::endl;
    std::cout << "Total Writes: " << dsMgr.GetNumWrites() << std::endl;
    
    if (bMgr.GetTotalRequests() > 0) {
        double hitRate = (double)bMgr.GetHitCount() / bMgr.GetTotalRequests() * 100.0;
        std::cout << "Final Hit Rate: " << hitRate << "%" << std::endl;
    }

    dsMgr.CloseFile();

    return 0;
}
