#include "InvertedIndex.h"
#include <mutex>
#include <sstream>
#include <cmath>
#include <algorithm>
#include <unordered_set>
#include <unordered_map>

void InvertedIndex::addLog(int log_id, const std::string& content) {
    std::unique_lock<std::shared_mutex> lock(rwMutex);  // 独占写锁

    std::unordered_set<std::string> wordsInDoc;        // 去重：同一条日志内词不重复计 TF
    std::stringstream ss(content);
    std::string word;
    while (ss >> word) {
        wordsInDoc.insert(word);
    }

    for (const auto& w : wordsInDoc) {
        index[w].push_back(log_id);
    }

    ++totalDocs;
}

// TF-IDF 评分：
// TF = 词在目标文档中出现次数（= 1，本系统每条日志只记一次）
// IDF = log(N / df)，df = 包含该词的总文档数。词的稀有程度越高，IDF 越大，相关性分数越高。
std::vector<SearchEntry> InvertedIndex::search(const std::string& word) const {
    std::shared_lock<std::shared_mutex> lock(rwMutex);  // 共享读锁

    std::vector<SearchEntry> results;

    auto it = index.find(word);
    if (it == index.end()) return results;

    int df = static_cast<int>(it->second.size());        // 文档频率
    double idf = totalDocs > 0 ? std::log(static_cast<double>(totalDocs) / df) : 0.0;

    // 遍历所有包含该词的文档，计算 TF-IDF 分数
    for (int log_id : it->second) {
        results.push_back({ log_id, idf });             // TF=1，所以 score = idf
    }

    std::sort(results.begin(), results.end());           // 按分数降序
    return results;
}

// 多关键词搜索：取交集，再按各词分数求和排序
std::vector<SearchEntry> InvertedIndex::searchMulti(const std::vector<std::string>& words) const {
    std::shared_lock<std::shared_mutex> lock(rwMutex);

    if (words.empty()) return {};

    // 第一步：分别查出每个词的结果
    std::vector<std::vector<SearchEntry>> partials;
    for (const auto& w : words) {
        auto it = index.find(w);
        if (it == index.end()) return {};               // 任一词不存在则无结果

        std::vector<SearchEntry> r;
        int df = static_cast<int>(it->second.size());
        double idf = totalDocs > 0 ? std::log(static_cast<double>(totalDocs) / df) : 0.0;
        for (int log_id : it->second) {
            r.push_back({ log_id, idf });
        }
        partials.push_back(std::move(r));
    }

    // 第二步：取交集（只保留在所有词中都出现的 log_id）
    std::unordered_set<int> targetIds;
    for (const auto& e : partials[0]) targetIds.insert(e.log_id);
    for (size_t i = 1; i < partials.size(); ++i) {
        std::unordered_set<int> s;
        for (const auto& e : partials[i]) s.insert(e.log_id);
        std::unordered_set<int> next;
        for (int id : targetIds) {
            if (s.count(id)) next.insert(id);
        }
        targetIds = std::move(next);
        if (targetIds.empty()) return {};
    }

    // 第三步：求各关键词分数之和，按总分排序
    std::unordered_map<int, double> scoreMap;
    for (const auto& partial : partials) {
        for (const auto& e : partial) {
            scoreMap[e.log_id] += e.score;
        }
    }

    std::vector<SearchEntry> results;
    for (int id : targetIds) {
        results.push_back({ id, scoreMap[id] });
    }
    std::sort(results.begin(), results.end());           // 按总分数降序
    return results;
}
