#pragma once
#include <unordered_map>
#include <vector>
#include <string>
#include <shared_mutex>

// 搜索结果条目：日志ID + 相关性分数
struct SearchEntry {
    int log_id;
    double score;       // TF-IDF 相关性分数

    // 按分数降序排列（分数高的排前面）
    bool operator<(const SearchEntry& other) const {
        return score > other.score;
    }
};

class InvertedIndex {
private:
    std::unordered_map<std::string, std::vector<int>> index;   // word -> [log_id, ...]
    mutable std::shared_mutex rwMutex;                         // 读写锁
    int totalDocs = 0;                                         // 总文档数（用于 IDF 计算）

public:
    // 添加日志（独占写锁）
    void addLog(int log_id, const std::string& content);

    // 查询关键词（共享读锁，TF-IDF 排序返回）
    std::vector<SearchEntry> search(const std::string& word) const;

    // 批量查询多关键词（取交集再按总分数排序）
    std::vector<SearchEntry> searchMulti(const std::vector<std::string>& words) const;
};
