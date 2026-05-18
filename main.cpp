#include "ThreadPool.h"
#include "LogParser.h"
#include "InvertedIndex.h"
#include "include/httplib.h"
#include "include/nlohmann/json.hpp"

#include <fstream>
#include <iostream>
#include <shared_mutex>
#include <map>
#include <sstream>
#include <algorithm>

#ifdef _WIN32
#include <windows.h>
#endif

using json = nlohmann::json;

// 默认配置加载
struct Config {
    int port = 8080;
    std::string host = "0.0.0.0";
    int thread_count = 4;
    std::string log_path = "logs/test.log";
    std::string static_path = "static/index.html";
    std::string css_path    = "static/style.css";
    std::string js_path     = "static/app.js";
};

//配置加载函数：从 JSON 文件读取配置项，覆盖默认值
bool loadConfig(const std::string& path, Config& cfg) {
    std::ifstream fin(path);
    if (!fin.is_open()) return false;

    try {
        json j;
        fin >> j;
        if (j.contains("port"))          cfg.port         = j["port"];
        if (j.contains("host"))          cfg.host         = j["host"];
        if (j.contains("thread_count"))  cfg.thread_count = j["thread_count"];
        if (j.contains("log_path"))     cfg.log_path     = j["log_path"];
        if (j.contains("static_path"))   cfg.static_path  = j["static_path"];
        if (j.contains("css_path"))      cfg.css_path     = j["css_path"];
        if (j.contains("js_path"))      cfg.js_path      = j["js_path"];
    } catch (...) {
        return false;
    }
    return true;
}

// 解析查询参数中的 level: 前缀
void parseQuery(const std::string& raw,
                std::vector<std::string>& keywords,
                std::string& levelFilter) {
    std::stringstream ss(raw);
    std::string token;
    while (ss >> token) {
        if (token.rfind("level:", 0) == 0) {
            levelFilter = token.substr(6);
        } else {
            keywords.push_back(token);
        }
    }
}

// 主函数
int main() {
#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8);
#endif

    // 加载配置 
    Config cfg;
    if (!loadConfig("config.json", cfg)) {
        std::cout << "config.json not found, using defaults." << std::endl;
    } else {
        std::cout << "Config loaded: port=" << cfg.port
                  << ", threads=" << cfg.thread_count
                  << ", log_path=" << cfg.log_path << std::endl;
    }

    InvertedIndex index;
    std::unordered_map<int, Log> logStore;
	//读并发，写独占
    std::shared_mutex storeMutex;

    // 解析日志文件 
    std::ifstream fin(cfg.log_path);
    if (!fin.is_open()) {
        std::cout << "Failed to open " << cfg.log_path << std::endl;
        return 1;
    }

    std::string line;
    int log_id = 0;

    {
        ThreadPool pool(cfg.thread_count);
        while (std::getline(fin, line)) {
            ++log_id;
            pool.enqueue([line, log_id, &index, &logStore, &storeMutex]() {
                Log log = LogParser::parseLine(line);
                log.id = log_id;
                std::string text = log.level + " " + log.content;
                index.addLog(log_id, text);
                //写入正排存储
                std::unique_lock<std::shared_mutex> lock(storeMutex);
                logStore[log_id] = log;
            });
        }
    }

    fin.close();
    std::cout << "Log processing done. Starting Web service..." << std::endl;

    // HTTP  
    httplib::Server svr;

    // HTML
    svr.Get("/", [&](const httplib::Request&, httplib::Response& res) {
        std::ifstream fin(cfg.static_path, std::ios::binary);
        if (!fin.is_open()) {
            res.set_content("static/index.html not found", "text/plain");
            return;
        }
        std::stringstream ss;
        ss << fin.rdbuf();
        res.set_content(ss.str(), "text/html; charset=utf-8");
    });

    // CSS 
    svr.Get("/static/style.css", [&](const httplib::Request&, httplib::Response& res) {
        std::ifstream fin(cfg.css_path, std::ios::binary);
        if (!fin.is_open()) {
            res.status = 404;
            res.set_content("style.css not found", "text/plain");
            return;
        }
        std::stringstream ss;
        ss << fin.rdbuf();
        res.set_content(ss.str(), "text/css; charset=utf-8");
    });

    // JS 
    svr.Get("/static/app.js", [&](const httplib::Request&, httplib::Response& res) {
        std::ifstream fin(cfg.js_path, std::ios::binary);
        if (!fin.is_open()) {
            res.status = 404;
            res.set_content("app.js not found", "text/plain");
            return;
        }
        std::stringstream ss;
        ss << fin.rdbuf();
        res.set_content(ss.str(), "application/javascript; charset=utf-8");
    });

    // 搜索接口
    // 参数：word (关键词), level (级别过滤), page (页码), size (每页条数)
    svr.Get("/search", [&](const httplib::Request& req, httplib::Response& res) {
        std::string raw = req.get_param_value("word");
        std::vector<std::string> keywords;
        std::string levelFilter;
        parseQuery(raw, keywords, levelFilter);

        if (keywords.empty()) {
            json j;
            j["code"]  = 0;
            j["total"] = 0;
            j["page"]  = 1;
            j["size"]  = 20;
            j["data"]  = json::array();
            res.set_content(j.dump(), "application/json");
            return;
        }

        // 多关键词搜索（取交集 + TF-IDF 排序）
        std::vector<SearchEntry> results = index.searchMulti(keywords);

        // 收集完整日志信息，同时过滤 level
        json data = json::array();
        int total = 0;
        {
            std::shared_lock<std::shared_mutex> lock(storeMutex);
            for (const auto& entry : results) {
                auto it = logStore.find(entry.log_id);
                if (it == logStore.end()) continue;

                const Log& log = it->second;
                if (!levelFilter.empty() && log.level != levelFilter) continue;

                json item;
                item["id"]     = log.id;
                item["time"]   = log.time;
                item["level"]  = log.level;
                item["content"]= log.content;
                item["score"]  = entry.score;
                data.push_back(item);
            }
            total = static_cast<int>(data.size());
        }

        // 分页
        int page = 1, size = 20;
        if (req.has_param("page")) page = std::stoi(req.get_param_value("page"));
        if (req.has_param("size")) size = std::stoi(req.get_param_value("size"));
        if (page < 1) page = 1;
        if (size < 1 || size > 200) size = 20;

        int start = (page - 1) * size;
        int end   = std::min(start + size, static_cast<int>(data.size()));
        json pageData = json::array();
        if (start < static_cast<int>(data.size())) {
            for (int i = start; i < end; ++i) {
                pageData.push_back(data[i]);
            }
        }

        json j;
        j["code"]  = 0;
        j["total"] = total;
        j["page"]  = page;
        j["size"]  = size;
        j["data"]  = pageData;

        res.set_content(j.dump(), "application/json");
    });

    // 详情接口
    svr.Get("/log", [&](const httplib::Request& req, httplib::Response& res) {
        if (!req.has_param("id")) {
            json j; j["code"] = 1; j["error"] = "missing id";
            res.set_content(j.dump(), "application/json");
            return;
        }
        int id = std::stoi(req.get_param_value("id"));
        std::shared_lock<std::shared_mutex> lock(storeMutex);
        auto it = logStore.find(id);
        if (it == logStore.end()) {
            json j; j["code"] = 1; j["error"] = "not found";
            res.set_content(j.dump(), "application/json");
            return;
        }

        const Log& log = it->second;
        json j;
        j["code"]   = 0;
        j["id"]     = id;
        j["time"]   = log.time;
        j["level"]  = log.level;
        j["content"]= log.content;

        res.set_content(j.dump(), "application/json");
    });

    std::cout << "Server listening on " << cfg.host << ":" << cfg.port << std::endl;
    svr.listen(cfg.host.c_str(), cfg.port);

    return 0;
}
