#include "ThreadPool.h"

ThreadPool::ThreadPool(size_t numThreads) : stop(false) {
    for (size_t i = 0; i < numThreads; ++i) {
        workers.emplace_back([this]() {
            while (true) {
				//保存等待执行的任务
                std::function<void()> task;

                {
                    std::unique_lock<std::mutex> lock(this->queueMutex);

                    // 等待任务
                    this->condition.wait(lock, [this]() {
                        return this->stop || !this->tasks.empty();
                        });

                    // 如果停止且没有任务了，就退出
                    if (this->stop && this->tasks.empty()) {
                        return;
                    }

                    // 取任务
                    task = std::move(this->tasks.front());
                    this->tasks.pop();
                }

                // 执行任务
                task();
            }
            });
    }
}

void ThreadPool::enqueue(std::function<void()> task) {
    {
        std::unique_lock<std::mutex> lock(queueMutex);
        tasks.emplace(task);
    }
    condition.notify_one(); // 唤醒一个线程
}

ThreadPool::~ThreadPool() {
    {
        std::unique_lock<std::mutex> lock(queueMutex);
        stop = true;
    }

    condition.notify_all();

    for (std::thread& worker : workers) {
        worker.join();
    }
}