编译器使用mingw C++14
如果使用其他编译器可以将main.cpp和header.h中的
#include <mingw.thread.h>
#include <mingw.mutex.h>
修改为
#include <thread.h>
#include <mutex.h>


编译：
g++ main.cpp DSMgr.cpp BMgr.cpp -o main
运行：
./main.exe -a lru -t 4

-a可以选择使用的算法
-a lru
-a lru2
-a clock
分别表示LRU LRU2 CLOCK算法
-t表示使用的线程数
其中只对lru算法实现了多线程
lru2和clock只能用线程数为1