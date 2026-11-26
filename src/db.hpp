#pragma once
#include "json.hpp"
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

using Json = nlohmann::json;
using Params = std::vector<Json>;
namespace fs = std::filesystem;
std::string setting(const char* name, const std::string& fallback = {});
std::string defaultEngine();
const std::vector<std::pair<std::string, std::vector<std::string>>>& tables();

class Database {
    struct Impl;
    std::unique_ptr<Impl> impl;
public:
    const std::string engine;
    explicit Database(std::string kind = defaultEngine(), bool write = false);
    ~Database();
    Json query(const std::string& sql, const Params& params = {});
    long long exec(const std::string& sql, const Params& params = {});
    Json one(const std::string& sql, const Params& params = {});
    void insert(const std::string& table, const Json& row);
    void commit();
    bool hasTable(const std::string& name);
};
void initialize();
void migrate(const std::string& from);
