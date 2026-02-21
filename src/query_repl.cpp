#include "lsm_engine.h"
#include "query_parser.h"
#include "query_optimizer.h"
#include "query_executor.h"

#include <iostream>
#include <string>
#include <iomanip>
#include <sstream>
#include <cstdlib>

#ifdef _WIN32
#include <windows.h>
#endif

static void clear_screen() {
#ifdef _WIN32
    std::system("cls");
#else
    std::system("clear");
#endif
}

static void print_banner() {
    std::cout
        << "===========================================================\n"
        << "     _     ____  __  __  ___  _                            \n"
        << "    | |   / ___||  \\/  |/ _ \\| |                         \n"
        << "    | |   \\___ \\| |\\/| | | | | |                        \n"
        << "    | |___ ___) | |  | | |_| | |___                       \n"
        << "    |_____|____/|_|  |_|\\__\\_\\_____|                    \n"
        << "                                                           \n"
        << "    LSMQL - Query Language for LSM Key-Value Store         \n"
        << "    Built on LSM-Tree Storage Engine v1.0                  \n"
        << "===========================================================\n"
        << "\n"
        << "  Type HELP for commands, EXIT to quit.\n"
        << "  Use EXPLAIN <query> to see the query optimizer at work.\n"
        << "\n";
}

static std::string format_time(double ms) {
    std::ostringstream os;
    if (ms < 1.0)
        os << std::fixed << std::setprecision(0) << (ms * 1000.0) << " us";
    else if (ms < 1000.0)
        os << std::fixed << std::setprecision(2) << ms << " ms";
    else
        os << std::fixed << std::setprecision(2) << (ms / 1000.0) << " s";
    return os.str();
}

int main(int argc, char* argv[]) {
#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8);
#endif

    std::string data_dir = "lsmql_data";
    if (argc > 1)
        data_dir = argv[1];

    lsm::EngineOptions opts;
    opts.data_dir = data_dir;

    lsm::LSMEngine engine(opts);

    try {
        engine.open();
    } catch (const std::exception& e) {
        std::cerr << "Failed to open database: " << e.what() << "\n";
        return 1;
    }

    lsm::QueryOptimizer optimizer(engine);
    lsm::QueryExecutor  executor(engine, optimizer);

    print_banner();
    std::cout << "  Database: " << data_dir << "\n\n";

    std::string line;
    bool running = true;

    while (running) {
        if (executor.is_batch_mode())
            std::cout << "lsmql[batch]> ";
        else
            std::cout << "lsmql> ";

        std::cout.flush();

        if (!std::getline(std::cin, line)) {
            std::cout << "\n";
            break;
        }

        // Trim whitespace
        size_t start = line.find_first_not_of(" \t\r\n");
        if (start == std::string::npos)
            continue;
        size_t end = line.find_last_not_of(" \t\r\n");
        line = line.substr(start, end - start + 1);

        if (line.empty())
            continue;

        // Remove trailing semicolons (SQL habit)
        while (!line.empty() && line.back() == ';')
            line.pop_back();

        if (line.empty())
            continue;

        // Parse to check for special commands
        std::string parse_error;
        lsm::QueryNode parsed = lsm::QueryParser::parse(line, parse_error);

        if (parsed.type == lsm::QueryType::EXIT_CMD) {
            std::cout << "Goodbye!\n";
            running = false;
            continue;
        }

        if (parsed.type == lsm::QueryType::CLEAR) {
            clear_screen();
            print_banner();
            continue;
        }

        lsm::QueryResult result = executor.execute(line);

        if (!result.success) {
            std::cout << "ERROR: " << result.error << "\n";
        } else {
            std::string output = result.format();
            if (!output.empty())
                std::cout << output;

            if (parsed.type != lsm::QueryType::HELP &&
                parsed.type != lsm::QueryType::EXPLAIN &&
                parsed.type != lsm::QueryType::BEGIN_BATCH) {
                std::cout << "  (" << format_time(result.elapsed_ms) << ")\n";
            }
        }
        std::cout << "\n";
    }

    engine.close();
    return 0;
}
