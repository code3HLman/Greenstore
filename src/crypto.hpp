#pragma once
#include <string>
std::string randomHex(unsigned count);
std::string uuid();
std::string hashToken(const std::string& raw);
std::string hashPassword(const std::string& password,const std::string& saltHex);
bool sameHash(const std::string& a,const std::string& b);
