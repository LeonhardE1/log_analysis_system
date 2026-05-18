#pragma once
#include <vector>
#include <thread>
#include <queue>
#include <mutex>
#include <condition_variable>
#include <functional>

class ThreadPool {
public:
    // 构造函数：创建线程池
    ThreadPool(size_t numThreads);

    // 析构函数：销毁线程池
    ~ThreadPool();

    // 添加任务
    void enqueue(std::function<void()> task);

private:
    // 线程列表
    std::vector<std::thread> workers;

    // 任务队列
    std::queue<std::function<void()>> tasks;

    // 同步工具
    std::mutex queueMutex;
    std::condition_variable condition;

    // 是否停止
    bool stop;
};