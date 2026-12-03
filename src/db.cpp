#include "db.hpp"
#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <regex>
#include <set>
#include <sstream>
#include <stdexcept>
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#include <winsqlite/winsqlite3.h>
#include <sql.h>
#include <sqlext.h>
#include <oleauto.h>
#else
#include "sqlite3.h"
#endif

std::string setting(const char* name, const std::string& fallback) {
    const char* value = std::getenv(name);
    return value && *value ? value : fallback;
}
std::string defaultEngine() {
#ifdef _WIN32
    return setting("GREENSTORE_DB", "access");
#else
    return setting("GREENSTORE_DB", "sqlite");
#endif
}
const std::vector<std::pair<std::string,std::vector<std::string>>>& tables() {
    static const std::vector<std::pair<std::string,std::vector<std::string>>> all = {
        {"customers",{"uid","email","display_name","passhash","user_role"}},
        {"products",{"pid","category","title","specs","price","stock","active"}},
        {"purchases",{"oid","uid","request_key","created_at","recipient","phone","address","order_status"}},
        {"purchase_items",{"oid","pid","item_name","unit_price","quantity"}},
        {"sessions",{"token_hash","uid","expires_at"}},
        {"reviews",{"pid","uid","stars","review_text","review_date"}},
        {"shop_settings",{"setting_key","setting_value"}}};
    return all;
}
static std::string join(const std::vector<std::string>& v, const std::string& delimiter) {
    std::string result;
    for (auto& s : v) { if (!result.empty()) result += delimiter; result += s; }
    return result;
}
static fs::path dataDir() {
#ifdef _WIN32
    const wchar_t* path = _wgetenv(L"GREENSTORE_DATA");
    return path && *path ? fs::path(path) : fs::path(L"data");
#else
    return fs::u8path(setting("GREENSTORE_DATA", "data"));
#endif
}

#ifdef _WIN32
static std::wstring wide(const std::string& s) {
    if (s.empty()) return {};
    int n=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,s.data(),int(s.size()),nullptr,0);
    if (!n) throw std::runtime_error("Invalid UTF-8");
    std::wstring w(n,L'\0');
    MultiByteToWideChar(CP_UTF8,0,s.data(),int(s.size()),w.data(),n);
    return w;
}
static std::string utf8(const std::wstring& w) {
    if(w.empty()) return {};
    int n=WideCharToMultiByte(CP_UTF8,0,w.data(),int(w.size()),nullptr,0,nullptr,nullptr);
    std::string s(n,'\0');
    WideCharToMultiByte(CP_UTF8,0,w.data(),int(w.size()),s.data(),n,nullptr,nullptr);
    return s;
}
static void check(SQLRETURN r, SQLSMALLINT type, SQLHANDLE handle) {
    if (SQL_SUCCEEDED(r)) return;
    std::string message;
    for (SQLSMALLINT record = 1; handle && record <= 32; ++record) {
        SQLWCHAR state[6]{}, detail[2048]{};
        SQLSMALLINT length = 0;
        SQLINTEGER native = 0;
        auto result = SQLGetDiagRecW(type, handle, record, state, &native, detail, 2048, &length);
        if (!SQL_SUCCEEDED(result)) break;
        if (!message.empty()) message += "\n";
        message += "ODBC " + utf8(state) + " (" + std::to_string(native) + "): " + utf8(detail);
    }
    throw std::runtime_error(message.empty() ? "ODBC: diagnostic unavailable" : message);
}
static std::string dialect(const std::string& sql) {
    static const std::regex identifier([] {
        std::set<std::string> words;
        for(auto& t:tables()){words.insert(t.first);words.insert(t.second.begin(),t.second.end());}
        return "\\b("+join({words.begin(),words.end()},"|")+")\\b";
    }());
    return std::regex_replace(sql,identifier,"[$1]");
}
static void createAccess(const fs::path& path) {
    // DAO creates the native .accdb file. The web process uses ODBC afterwards.
    HRESULT hr=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
    if(FAILED(hr)) throw std::runtime_error("COM initialization failed");
    struct Apartment {~Apartment(){CoUninitialize();}} apartment;
    CLSID cls{};
    if(FAILED(CLSIDFromProgID(L"DAO.DBEngine.120",&cls)))
        throw std::runtime_error("Установите Access или Access Runtime той же разрядности, что и программа.");
    IDispatch* dao=nullptr;
    if(FAILED(CoCreateInstance(cls,nullptr,CLSCTX_INPROC_SERVER,IID_IDispatch,reinterpret_cast<void**>(&dao))))
        throw std::runtime_error("Компонент DAO недоступен. Проверьте разрядность Access и Greenstore.");
    struct Release { IDispatch* p; ~Release(){p->Release();} } release{dao};
    wchar_t method[]=L"CreateDatabase"; LPOLESTR name=method; DISPID id{};
    if(FAILED(dao->GetIDsOfNames(IID_NULL,&name,1,LOCALE_USER_DEFAULT,&id)))
        throw std::runtime_error("DAO.CreateDatabase unavailable");
    VARIANTARG args[3]{}; args[0].vt=VT_I4; args[0].lVal=128;
    args[1].vt=VT_BSTR; args[1].bstrVal=SysAllocString(L";LANGID=0x0419;CP=1251;COUNTRY=0");
    args[2].vt=VT_BSTR; args[2].bstrVal=SysAllocString(fs::absolute(path).c_str());
    DISPPARAMS params{args,nullptr,3,0}; VARIANT result{}; EXCEPINFO info{};
    hr=dao->Invoke(id,IID_NULL,LOCALE_USER_DEFAULT,DISPATCH_METHOD,&params,&result,&info,nullptr);
    std::wstring why=info.bstrDescription?info.bstrDescription:L"";
    SysFreeString(info.bstrSource);SysFreeString(info.bstrDescription);SysFreeString(info.bstrHelpFile);
    for(auto& arg:args) VariantClear(&arg);
    VariantClear(&result);
    if(FAILED(hr)) throw std::runtime_error("Не удалось создать Access: "+utf8(why));
}
#endif

struct Database::Impl {
    sqlite3* sqlite=nullptr;
    bool done=false;
#ifdef _WIN32
    SQLHENV env=nullptr;
    SQLHDBC conn=nullptr;
    bool connected=false;
    Json odbc(const std::string& sql, const Params& args, long long* changed) {
        SQLHSTMT st=nullptr;
        check(SQLAllocHandle(SQL_HANDLE_STMT,conn,&st),SQL_HANDLE_DBC,conn);
        struct Cleanup {SQLHSTMT s; ~Cleanup(){SQLFreeHandle(SQL_HANDLE_STMT,s);}} cleanup{st};
        auto query=wide(sql);
        check(SQLPrepareW(st,query.data(),SQL_NTS),SQL_HANDLE_STMT,st);
        std::vector<std::wstring> ws(args.size());
        std::vector<SQLINTEGER> ints(args.size());
        std::vector<SQLLEN> lengths(args.size());
        for(size_t i=0;i<args.size();++i) {
            SQLRETURN r;
            if(args[i].is_number_integer()){
                ints[i]=args[i].get<int>();
                r=SQLBindParameter(st,SQLUSMALLINT(i+1),SQL_PARAM_INPUT,SQL_C_SLONG,SQL_INTEGER,
                    0,0,&ints[i],sizeof(SQLINTEGER),&lengths[i]);
            }else{
                ws[i]=wide(args[i].get<std::string>()); lengths[i]=SQLLEN(ws[i].size()*sizeof(wchar_t));
                r=SQLBindParameter(st,SQLUSMALLINT(i+1),SQL_PARAM_INPUT,SQL_C_WCHAR,SQL_WVARCHAR,
                    std::max<size_t>(ws[i].size(),1),0,ws[i].data(),lengths[i]+sizeof(wchar_t),&lengths[i]);
            }
            check(r,SQL_HANDLE_STMT,st);
        }
        SQLRETURN execution=SQLExecute(st);
        if(execution!=SQL_NO_DATA) check(execution,SQL_HANDLE_STMT,st);
        Json rows=Json::array();
        if(changed){SQLLEN n=0;check(SQLRowCount(st,&n),SQL_HANDLE_STMT,st);*changed=n;return rows;}
        SQLSMALLINT count=0;
        check(SQLNumResultCols(st,&count),SQL_HANDLE_STMT,st);
        std::vector<std::string> names;
        for(SQLUSMALLINT i=1;i<=count;++i){
            SQLWCHAR label[256]{}; SQLSMALLINT len,t,scale,nullable; SQLULEN size;
            check(SQLDescribeColW(st,i,label,256,&len,&t,&size,&scale,&nullable),SQL_HANDLE_STMT,st);
            auto name=utf8(label);std::transform(name.begin(),name.end(),name.begin(),[](unsigned char c){return char(std::tolower(c));});
            names.push_back(name);
        }
        static const std::set<std::string> numeric={"price","stock","active","unit_price","quantity","stars","votes","points"};
        while(true){
            auto r=SQLFetch(st);if(r==SQL_NO_DATA)break;check(r,SQL_HANDLE_STMT,st);
            Json row=Json::object();
            for(size_t i=0;i<names.size();++i){
                SQLWCHAR value[2048]{};SQLLEN len=0;
                check(SQLGetData(st,SQLUSMALLINT(i+1),SQL_C_WCHAR,value,sizeof(value),&len),SQL_HANDLE_STMT,st);
                if(len==SQL_NULL_DATA)row[names[i]]=nullptr;
                else if(numeric.count(names[i]))row[names[i]]=std::stoll(utf8(value));
                else row[names[i]]=utf8(value);
            }
            rows.push_back(std::move(row));
        }
        return rows;
    }
#endif
    Json execute(const std::string& sql,const Params& args,long long* changed) {
#ifdef _WIN32
        if(!sqlite)return odbc(sql,args,changed);
#endif
        sqlite3_stmt* stmt=nullptr;
        auto ok=[&](int n){if(n!=SQLITE_OK)throw std::runtime_error(sqlite3_errmsg(sqlite));};
        ok(sqlite3_prepare_v2(sqlite,sql.c_str(),-1,&stmt,nullptr));
        struct Finalize {sqlite3_stmt* s;~Finalize(){sqlite3_finalize(s);}} fin{stmt};
        for(size_t i=0;i<args.size();++i){
            if(args[i].is_string()){
                const auto& s=args[i].get_ref<const std::string&>();
                ok(sqlite3_bind_text(stmt,int(i+1),s.c_str(),int(s.size()),SQLITE_TRANSIENT));
            }else ok(sqlite3_bind_int64(stmt,int(i+1),args[i].get<long long>()));
        }
        Json result=Json::array();
        for(;;){
            int status=sqlite3_step(stmt);
            if(status==SQLITE_DONE)break;
            if(status!=SQLITE_ROW)throw std::runtime_error(sqlite3_errmsg(sqlite));
            Json row=Json::object();
            for(int i=0;i<sqlite3_column_count(stmt);++i){
                const char* k=sqlite3_column_name(stmt,i);
                if(sqlite3_column_type(stmt,i)==SQLITE_INTEGER)row[k]=sqlite3_column_int64(stmt,i);
                else if(sqlite3_column_type(stmt,i)==SQLITE_NULL)row[k]=nullptr;
                else row[k]=reinterpret_cast<const char*>(sqlite3_column_text(stmt,i));
            }
            result.push_back(std::move(row));
        }
        if(changed)*changed=sqlite3_changes(sqlite);
        return result;
    }
    ~Impl(){
        if(sqlite){sqlite3_close(sqlite);}
#ifdef _WIN32
        if(connected){if(!done)SQLEndTran(SQL_HANDLE_DBC,conn,SQL_ROLLBACK);SQLDisconnect(conn);}
        if(conn)SQLFreeHandle(SQL_HANDLE_DBC,conn);
        if(env)SQLFreeHandle(SQL_HANDLE_ENV,env);
#endif
    }
};

Database::Database(std::string kind,bool write):impl(std::make_unique<Impl>()),engine(std::move(kind)){
    fs::create_directories(dataDir());
    if(engine=="sqlite"){
        auto path=(dataDir()/"Greenstore.sqlite3").u8string();
        if(sqlite3_open(path.c_str(),&impl->sqlite)!=SQLITE_OK)throw std::runtime_error("Не удалось открыть SQLite");
        sqlite3_busy_timeout(impl->sqlite,15000);
        exec("PRAGMA foreign_keys=ON");exec(write?"BEGIN IMMEDIATE":"BEGIN");return;
    }
#ifdef _WIN32
    std::wstring connection;
    if(engine=="postgres"){
        connection=wide(setting("GREENSTORE_PG_ODBC"));
        if(connection.empty()) throw std::runtime_error("Укажите GREENSTORE_PG_ODBC.");
    }else if(engine=="access"){
        auto path=fs::absolute(dataDir()/"Greenstore.accdb");
        if(!fs::exists(path))throw std::runtime_error("Отсутствует Greenstore.accdb");
        auto dbq = path.lexically_normal().wstring();
        // ACE treats braces around an ordinary DBQ as part of the file name.
        // A short path is useful for names containing an ODBC delimiter.
        if (dbq.find(L';') != std::wstring::npos) {
            DWORD n = GetShortPathNameW(dbq.c_str(), nullptr, 0);
            std::wstring shortPath(n, L'\0');
            DWORD used = n ? GetShortPathNameW(dbq.c_str(), shortPath.data(), n) : 0;
            if (!used || used >= n || shortPath.find(L';') != std::wstring::npos)
                throw std::runtime_error("Для базы Access выберите каталог без точки с запятой: " + utf8(dbq));
            shortPath.resize(used);
            dbq = std::move(shortPath);
        }
        connection = L"DRIVER={Microsoft Access Driver (*.mdb, *.accdb)};DBQ=" + dbq + L";";
    }else throw std::runtime_error("Неизвестная СУБД");
    check(SQLAllocHandle(SQL_HANDLE_ENV,SQL_NULL_HANDLE,&impl->env),SQL_HANDLE_ENV,impl->env);
    check(SQLSetEnvAttr(impl->env,SQL_ATTR_ODBC_VERSION,(SQLPOINTER)SQL_OV_ODBC3,0),SQL_HANDLE_ENV,impl->env);
    check(SQLAllocHandle(SQL_HANDLE_DBC,impl->env,&impl->conn),SQL_HANDLE_ENV,impl->env);
    auto opened = SQLDriverConnectW(impl->conn, nullptr, connection.data(), SQL_NTS,
                                    nullptr, 0, nullptr, SQL_DRIVER_NOPROMPT);
    try {
        check(opened, SQL_HANDLE_DBC, impl->conn);
    } catch (const std::exception& error) {
        if (engine != "access") throw;
        auto file = fs::absolute(dataDir() / "Greenstore.accdb").lexically_normal();
        throw std::runtime_error("Не удалось открыть базу Access: " + file.u8string() + "\n" + error.what());
    }
    impl->connected=true;
    check(SQLSetConnectAttr(impl->conn,SQL_ATTR_AUTOCOMMIT,(SQLPOINTER)SQL_AUTOCOMMIT_OFF,0),SQL_HANDLE_DBC,impl->conn);
#else
    throw std::runtime_error("В Linux доступен режим SQLite. Для ODBC используйте сборку Windows.");
#endif
}
Database::~Database()=default;
Json Database::query(const std::string& sql,const Params& p){
#ifdef _WIN32
    if(engine=="access")return impl->execute(dialect(sql),p,nullptr);
#endif
    return impl->execute(sql,p,nullptr);
}
long long Database::exec(const std::string& sql,const Params& p){
    long long n=0;
#ifdef _WIN32
    if(engine=="access"){impl->execute(dialect(sql),p,&n);return n;}
#endif
    impl->execute(sql,p,&n);return n;
}
Json Database::one(const std::string& sql,const Params& p){auto a=query(sql,p);return a.empty()?Json(nullptr):a.front();}
void Database::insert(const std::string& table,const Json& row){
    for(auto& [name,fields]:tables()) if(table==name){
        Params values;for(auto& k:fields)values.push_back(row.at(k));
        exec("INSERT INTO "+table+" ("+join(fields,",")+") VALUES ("+join(std::vector<std::string>(fields.size(),"?"),",")+")",values);return;
    }
    throw std::logic_error("Unknown table");
}
void Database::commit(){
    if(impl->sqlite)exec("COMMIT");
#ifdef _WIN32
    else check(SQLEndTran(SQL_HANDLE_DBC,impl->conn,SQL_COMMIT),SQL_HANDLE_DBC,impl->conn);
#endif
    impl->done=true;
}
bool Database::hasTable(const std::string& name){
    if(engine=="sqlite")return !one("SELECT name FROM sqlite_master WHERE type='table' AND name=?",{name}).is_null();
#ifdef _WIN32
    SQLHSTMT st=nullptr;check(SQLAllocHandle(SQL_HANDLE_STMT,impl->conn,&st),SQL_HANDLE_DBC,impl->conn);
    struct Free{SQLHSTMT s;~Free(){SQLFreeHandle(SQL_HANDLE_STMT,s);}} cleanup{st};
    if(engine=="postgres")return !one("SELECT table_name FROM information_schema.tables WHERE table_schema=current_schema() AND table_name=?",{name}).is_null();
    auto w=wide(name);SQLWCHAR type[]=L"TABLE";
    check(SQLTablesW(st,nullptr,0,nullptr,0,w.data(),SQL_NTS,type,SQL_NTS),SQL_HANDLE_STMT,st);
    SQLRETURN r=SQLFetch(st);if(r==SQL_NO_DATA)return false;check(r,SQL_HANDLE_STMT,st);return true;
#else
    return false;
#endif
}
static void schema(Database& db){
    auto type=[&](int n){return std::string(db.engine=="access"?"TEXT(":"VARCHAR(")+std::to_string(n)+")";};
    std::string i=db.engine=="access"?"LONG":"INTEGER";
    db.exec("CREATE TABLE customers (uid "+type(36)+" PRIMARY KEY,email "+type(180)+" NOT NULL,display_name "+type(80)+" NOT NULL,passhash "+type(200)+" NOT NULL,user_role "+type(12)+" NOT NULL)");
    db.exec("CREATE UNIQUE INDEX ux_customer_email ON customers (email)");
    db.exec("CREATE TABLE products (pid "+type(36)+" PRIMARY KEY,category "+type(12)+" NOT NULL,title "+type(160)+" NOT NULL,specs "+type(250)+" NOT NULL,price "+i+" NOT NULL,stock "+i+" NOT NULL,active "+i+" NOT NULL)");
    db.exec("CREATE TABLE purchases (oid "+type(36)+" PRIMARY KEY,uid "+type(36)+" NOT NULL,request_key "+type(36)+" NOT NULL,created_at "+type(32)+" NOT NULL,recipient "+type(80)+" NOT NULL,phone "+type(32)+" NOT NULL,address "+type(240)+" NOT NULL,order_status "+type(20)+" NOT NULL,CONSTRAINT fk_buyer FOREIGN KEY(uid) REFERENCES customers(uid))");
    db.exec("CREATE UNIQUE INDEX ux_request ON purchases(uid,request_key)");
    db.exec("CREATE TABLE purchase_items (oid "+type(36)+" NOT NULL,pid "+type(36)+" NOT NULL,item_name "+type(160)+" NOT NULL,unit_price "+i+" NOT NULL,quantity "+i+" NOT NULL,CONSTRAINT pk_items PRIMARY KEY(oid,pid),CONSTRAINT fk_purchase FOREIGN KEY(oid) REFERENCES purchases(oid),CONSTRAINT fk_product FOREIGN KEY(pid) REFERENCES products(pid))");
    db.exec("CREATE TABLE sessions (token_hash "+type(64)+" PRIMARY KEY,uid "+type(36)+" NOT NULL,expires_at "+type(32)+" NOT NULL,CONSTRAINT fk_session_user FOREIGN KEY(uid) REFERENCES customers(uid))");
}
static void extendSchema(Database& db) {
    auto text = [&](int size) {
        return std::string(db.engine == "access" ? "TEXT(" : "VARCHAR(") + std::to_string(size) + ")";
    };
    if (!db.hasTable("reviews")) {
        db.exec("CREATE TABLE reviews (pid " + text(36) + " NOT NULL,uid " + text(36) +
                " NOT NULL,stars INTEGER NOT NULL,review_text " + text(250) +
                " NOT NULL,review_date " + text(32) +
                " NOT NULL,CONSTRAINT pk_reviews PRIMARY KEY(pid,uid),"
                "CONSTRAINT fk_review_product FOREIGN KEY(pid) REFERENCES products(pid),"
                "CONSTRAINT fk_review_customer FOREIGN KEY(uid) REFERENCES customers(uid))");
    }
    if (!db.hasTable("shop_settings")) {
        db.exec("CREATE TABLE shop_settings (setting_key " + text(40) +
                " PRIMARY KEY,setting_value " + text(180) + " NOT NULL)");
    }
}
void initialize(){
#ifdef _WIN32
    fs::create_directories(dataDir());
    auto path=dataDir()/"Greenstore.accdb";
    if(defaultEngine()=="access"&&!fs::exists(path))createAccess(path);
#endif
    Database db(defaultEngine(), true);
    if (!db.hasTable("products")) schema(db);
    for (const auto* name : {"customers","purchases","purchase_items","sessions"}) {
        if (!db.hasTable(name))
            throw std::runtime_error(std::string("В базе отсутствует обязательная таблица: ") + name);
    }
    extendSchema(db);
    if (db.one("SELECT setting_value FROM shop_settings WHERE setting_key=?", {"seed_300"}).is_null()) {
        std::ifstream input("catalog.json");
        Json catalog;
        input >> catalog;
        std::set<std::string> existing;
        for (const auto& row : db.query("SELECT pid FROM products")) existing.insert(row.at("pid"));
        for (const auto& item : catalog) {
            if (existing.insert(item.at("pid")).second) db.insert("products", item);
        }
        db.insert("shop_settings", {{"setting_key","seed_300"},{"setting_value","1"}});
    }
    db.commit();
}
void migrate(const std::string& from){
    if(from!="access"&&from!="sqlite")throw std::runtime_error("Источник должен быть access или sqlite.");
    Database old(from), target("postgres",true);
    if(!target.query("SELECT table_name FROM information_schema.tables WHERE table_schema=current_schema()").empty())
        throw std::runtime_error("Целевая схема PostgreSQL должна быть пустой.");
    schema(target);
    extendSchema(target);
    for(auto& [name,fields]:tables()){
        if(name=="sessions" || ((name=="reviews" || name=="shop_settings") && !old.hasTable(name)))continue;
        auto sql="SELECT "+join(fields,",")+" FROM "+name;
        auto source=old.query(sql);
        for(auto& row:source)target.insert(name,row);
        auto copy=target.query(sql);
        std::sort(source.begin(),source.end());std::sort(copy.begin(),copy.end());
        if(copy!=source)throw std::runtime_error("Данные не совпали: "+name);
        std::cout<<name<<": "<<source.size()<<"\n";
    }
    target.commit();
}
