#include "LogParser.h"
#include <sstream>

Log LogParser::parseLine(const std::string& line) {
    Log log;

    if (line.empty()) return log;

    const size_t TIMESTAMP_LEN = 19; // "YYYY-MM-DD HH:MM:SS"

    if (line.size() <= TIMESTAMP_LEN) {
        // 行长度不足，整行视为 content
        log.content = line;
        return log;
    }

    // 提取时间戳
    log.time = line.substr(0, TIMESTAMP_LEN);

    // 时间戳后应有一个空格
    size_t pos = TIMESTAMP_LEN;
    if (line[pos] != ' ') {
        // 格式不符，剩余部分作为 content
        log.content = line.substr(pos);
        return log;
    }
    pos++; // 跳过空格

    // 提取 LEVEL（读到下一个空格或行尾）
    size_t levelEnd = line.find(' ', pos);
    if (levelEnd == std::string::npos) {
        // 没有空格，说明只有 LEVEL，content 为空
        log.level = line.substr(pos);
        return log;
    }
    log.level = line.substr(pos, levelEnd - pos);

    // 提取 content（LEVEL 之后的剩余内容，跳过一个空格）
    log.content = line.substr(levelEnd + 1);

    return log;
}
