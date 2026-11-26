#include "crypto.hpp"
#include <array>
#include <stdexcept>
#include <vector>
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#include <bcrypt.h>
#else
#include <openssl/evp.h>
#include <openssl/rand.h>
#endif
using Byte=unsigned char;
static std::string hex(const Byte* bytes,size_t n){
    const char* digits="0123456789abcdef";std::string out;
    for(size_t i=0;i<n;++i){out+=digits[bytes[i]>>4];out+=digits[bytes[i]&15];}return out;
}
std::string randomHex(unsigned n){
    std::vector<Byte> data(n);
#ifdef _WIN32
    if(BCryptGenRandom(nullptr,data.data(),n,BCRYPT_USE_SYSTEM_PREFERRED_RNG)<0)
#else
    if(RAND_bytes(data.data(),int(n))!=1)
#endif
        throw std::runtime_error("Secure RNG unavailable");
    return hex(data.data(),n);
}
std::string uuid(){
    auto s=randomHex(16);s[12]='4';
    s[16]="89ab"[std::stoi(s.substr(16,1),nullptr,16)&3];
    return s.substr(0,8)+"-"+s.substr(8,4)+"-"+s.substr(12,4)+"-"+s.substr(16,4)+"-"+s.substr(20);
}
#ifdef _WIN32
struct Sha {
    BCRYPT_ALG_HANDLE handle=nullptr;
    explicit Sha(ULONG flags){if(BCryptOpenAlgorithmProvider(&handle,BCRYPT_SHA256_ALGORITHM,nullptr,flags)<0)throw std::runtime_error("SHA256 provider unavailable");}
    ~Sha(){BCryptCloseAlgorithmProvider(handle,0);}
};
#endif
std::string hashToken(const std::string& raw){
    std::array<Byte,32> out{};
#ifdef _WIN32
    Sha sha(0);
    if(BCryptHash(sha.handle,nullptr,0,(PUCHAR)raw.data(),ULONG(raw.size()),out.data(),32)<0)
#else
    if(EVP_Digest(raw.data(),raw.size(),out.data(),nullptr,EVP_sha256(),nullptr)!=1)
#endif
        throw std::runtime_error("SHA256 failed");
    return hex(out.data(),out.size());
}
std::string hashPassword(const std::string& password,const std::string& saltHex){
    if(saltHex.size()!=32)throw std::runtime_error("Invalid password hash");
    std::vector<Byte> salt;
    for(size_t i=0;i<saltHex.size();i+=2)salt.push_back(Byte(std::stoul(saltHex.substr(i,2),nullptr,16)));
    std::array<Byte,32> out{};
#ifdef _WIN32
    Sha sha(BCRYPT_ALG_HANDLE_HMAC_FLAG);
    if(BCryptDeriveKeyPBKDF2(sha.handle,(PUCHAR)password.data(),ULONG(password.size()),salt.data(),ULONG(salt.size()),600000,out.data(),32,0)<0)
#else
    if(PKCS5_PBKDF2_HMAC(password.data(),int(password.size()),salt.data(),int(salt.size()),600000,EVP_sha256(),32,out.data())!=1)
#endif
        throw std::runtime_error("PBKDF2 failed");
    return saltHex+":"+hex(out.data(),out.size());
}
bool sameHash(const std::string& a,const std::string& b){
    if(a.size()!=b.size())return false;
    volatile unsigned diff=0;for(size_t i=0;i<a.size();++i)diff|=unsigned(a[i]^b[i]);return diff==0;
}
