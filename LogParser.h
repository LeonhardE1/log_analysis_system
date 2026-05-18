#pragma once
#include <string>

//解析日志文件中的每一行，提取时间戳、日志级别和日志内容
struct Log {
    int id = 0;
    std::string time;
    std::string level;
    std::string content;
};

class LogParser {
public:
    static Log parseLine(const std::string& line);
};