#include "lsm_engine.h"
#include "query_parser.h"
#include "query_optimizer.h"
#include "query_executor.h"

#include <iostream>
#include <sstream>
#include <iomanip>
#include <string>
#include <cstdio>

// Suppress engine debug output (flush/compaction messages) from stdout
// so that only clean JSON flows through the pipe to Python.
class NullBuf : public std::streambuf {
protected:
    int overflow(int c) override { return c; }
};

static std::string json_escape(const std::string& s) {
    std::string r;
    r.reserve(s.size() + 16);
    for (size_t i = 0; i < s.size(); ++i) {
        unsigned char c = static_cast<unsigned char>(s[i]);
        switch (c) {
            case '"':  r += "\\\""; break;
            case '\\': r += "\\\\"; break;
            case '\n': r += "\\n";  break;
            case '\r': r += "\\r";  break;
            case '\t': r += "\\t";  break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    snprintf(buf, sizeof(buf), "\\u%04x", c);
                    r += buf;
                } else {
                    r += static_cast<char>(c);
                }
        }
    }
    return r;
}

static std::string jstr(const std::string& s) {
    return "\"" + json_escape(s) + "\"";
}

static std::string to_json(const lsm::QueryResult& r, const lsm::QueryNode& q) {
    std::ostringstream os;
    os << "{\"ok\":" << (r.success ? "true" : "false");

    if (!r.success) {
        os << ",\"error\":" << jstr(r.error);
    } else if (!r.plan_text.empty()) {
        os << ",\"type\":\"plan\",\"text\":" << jstr(r.plan_text);
    } else if (!r.rows.empty()) {
        os << ",\"type\":\"rows\",\"rows\":[";
        for (size_t i = 0; i < r.rows.size(); ++i) {
            if (i) os << ",";
            os << "[" << jstr(r.rows[i].first) << ","
               << jstr(r.rows[i].second) << "]";
        }
        os << "],\"count\":" << r.rows.size();
    } else if (!r.keys.empty()) {
        os << ",\"type\":\"keys\",\"keys\":[";
        for (size_t i = 0; i < r.keys.size(); ++i) {
            if (i) os << ",";
            os << jstr(r.keys[i]);
        }
        os << "],\"count\":" << r.keys.size();
    } else if (!r.info.empty()) {
        os << ",\"type\":\"info\",\"info\":[";
        for (size_t i = 0; i < r.info.size(); ++i) {
            if (i) os << ",";
            os << "[" << jstr(r.info[i].first) << ","
               << jstr(r.info[i].second) << "]";
        }
        os << "]";
    } else {
        os << ",\"type\":\"value\"";
        os << ",\"value\":" << jstr(r.single_value);
        os << ",\"found\":" << (r.found ? "true" : "false");
        if (r.count > 0) os << ",\"count\":" << r.count;
    }

    (void)q;
    os << ",\"ms\":" << std::fixed << std::setprecision(3) << r.elapsed_ms;
    os << "}";
    return os.str();
}

static void send(const std::string& json) {
    fprintf(stdout, "%s\n", json.c_str());
    fflush(stdout);
}

int main(int argc, char* argv[]) {
    std::string data_dir = "rag_data";
    if (argc > 1) data_dir = argv[1];

    NullBuf null_buf;
    std::cout.flush();
    auto* saved_buf = std::cout.rdbuf(&null_buf);

    lsm::EngineOptions opts;
    opts.data_dir = data_dir;

    lsm::LSMEngine engine(opts);
    try {
        engine.open();
    } catch (const std::exception& e) {
        send("{\"ok\":false,\"error\":" + jstr(std::string("Engine open failed: ") + e.what()) + "}");
        std::cout.rdbuf(saved_buf);
        return 1;
    }

    lsm::QueryOptimizer optimizer(engine);
    lsm::QueryExecutor  executor(engine, optimizer);

    send("{\"ok\":true,\"type\":\"ready\"}");

    std::string line;
    while (std::getline(std::cin, line)) {
        while (!line.empty() && (line.back() == '\r' || line.back() == '\n'))
            line.pop_back();
        size_t start = line.find_first_not_of(" \t");
        if (start == std::string::npos) continue;
        if (start > 0) line = line.substr(start);
        while (!line.empty() && line.back() == ';')
            line.pop_back();
        if (line.empty()) continue;

        std::string err;
        lsm::QueryNode parsed = lsm::QueryParser::parse(line, err);

        if (parsed.type == lsm::QueryType::EXIT_CMD) {
            send("{\"ok\":true,\"type\":\"exit\"}");
            break;
        }
        if (parsed.type == lsm::QueryType::CLEAR ||
            parsed.type == lsm::QueryType::HELP) {
            send("{\"ok\":true,\"type\":\"ok\"}");
            continue;
        }

        lsm::QueryResult result = executor.execute(line);
        send(to_json(result, parsed));
    }

    engine.close();
    std::cout.rdbuf(saved_buf);
    return 0;
}
