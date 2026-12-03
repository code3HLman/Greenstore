#include "shop.hpp"
#include "db.hpp"
#include "crypto.hpp"
#include "httplib.h"
#include <algorithm>
#include <chrono>
#include <ctime>
#include <cstdio>
#include <csignal>
#include <deque>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <map>
#include <mutex>
#include <regex>
#include <set>
#include <sstream>

namespace {
using Request=httplib::Request;
using Response=httplib::Response;
const Json categories={{"cpu","Процессоры"},{"gpu","Видеокарты"},{"board","Материнские платы"},
    {"ram","Оперативная память"},{"ssd","Накопители"},{"psu","Блоки питания"},{"case","Корпуса"},{"cooler","Охлаждение"}};
const std::vector<std::string> statuses={"Новый","В сборке","Передан в доставку","Выполнен"};
const char* cookieName="greenstore_session";
struct Error:std::runtime_error{
    int status;
    Error(int status,const std::string& message):std::runtime_error(message),status(status){}
};
void require(bool ok,int status,const std::string& message){if(!ok)throw Error(status,message);}
std::string trim(const std::string& s){
    size_t n=s.find_first_not_of(" \t\r\n");
    return n==std::string::npos?"":s.substr(n,s.find_last_not_of(" \t\r\n")-n+1);
}
size_t units(const std::string& s){
    size_t n=0;
    for(unsigned char ch:s)if((ch&0xC0)!=0x80)n+=ch>=0xF0?2:1;
    return n;
}
std::string field(const Json& data,const char* k,size_t lo,size_t hi,bool strip=true){
    require(data.contains(k)&&data[k].is_string(),422,"Заполните поле: "+std::string(k));
    std::string s=data[k];if(strip)s=trim(s);auto n=units(s);
    require(n>=lo&&n<=hi&&s.find('\0')==std::string::npos,422,"Проверьте поле: "+std::string(k));
    return s;
}
int number(const Json& j,const char* k,int lo,int hi){
    require(j.contains(k)&&j[k].is_number_integer()&&j[k]>=lo&&j[k]<=hi,422,"Проверьте числовое поле: "+std::string(k));
    return j[k].get<int>();
}
std::string stamp(int days=0){
    auto when=std::chrono::system_clock::to_time_t(std::chrono::system_clock::now()+std::chrono::hours(days*24));
    std::tm t{};
#ifdef _WIN32
    gmtime_s(&t,&when);
#else
    gmtime_r(&when,&t);
#endif
    std::ostringstream out;out<<std::put_time(&t,"%Y-%m-%dT%H:%M:%S")<<".000000+00:00";return out.str();
}
std::string sessionKey(const Request& r){
    std::istringstream stream(r.get_header_value("Cookie"));std::string part;
    while(std::getline(stream,part,';')){
        part=trim(part);auto pos=part.find('=');
        if(pos!=std::string::npos&&part.substr(0,pos)==cookieName)return hashToken(part.substr(pos+1));
    }
    return "";
}
Json user(Database& db,const Request& r,bool optional=false,bool admin=false){
    auto hash=sessionKey(r);Json result=nullptr;
    if(!hash.empty())result=db.one("SELECT c.uid,c.email,c.display_name,c.user_role FROM customers AS c INNER JOIN sessions AS s ON c.uid=s.uid WHERE s.token_hash=? AND s.expires_at>?",{hash,stamp()});
    require(optional||!result.is_null(),401,"Войдите, чтобы продолжить.");
    require(!admin||result.at("user_role")=="admin",403,"Раздел доступен администратору.");
    return result;
}
std::string cookie(const std::string& value,int age){
    return std::string(cookieName)+"="+value+"; Path=/; HttpOnly; SameSite=Lax; Max-Age="+std::to_string(age)
        +(setting("GREENSTORE_HTTPS")=="1"?"; Secure":"");
}
void newSession(Database& db,const Request& r,Response& res,const Json& uid){
    auto token=randomHex(32);
    db.exec("DELETE FROM sessions WHERE expires_at<=? OR token_hash=?",{stamp(),sessionKey(r)});
    db.insert("sessions",{{"token_hash",hashToken(token)},{"uid",uid},{"expires_at",stamp(7)}});
    res.set_header("Set-Cookie",cookie(token,604800));
}
void loginLimit(const std::string& peer){
    using Clock=std::chrono::steady_clock;
    static std::map<std::string,std::deque<Clock::time_point>> attempts;
    auto at=Clock::now(),cutoff=at-std::chrono::minutes(5);
    for(auto it=attempts.begin();it!=attempts.end();){
        auto& q=it->second;
        while(!q.empty()&&q.front()<=cutoff)q.pop_front();
        if(q.empty())it=attempts.erase(it);else ++it;
    }
    auto& q=attempts[peer];require(q.size()<30,429,"Слишком много попыток. Попробуйте через пять минут.");q.push_back(at);
}
Json authenticate(Database& db,const Request& r,Response& res,const Json& j,bool registration){
    loginLimit(r.remote_addr);
    auto email=field(j,"email",3,180);
    std::transform(email.begin(),email.end(),email.begin(),[](unsigned char c){return char(std::tolower(c));});
    static const std::regex address(R"(^[^\s@]+@[^\s@]+\.[^\s@]+$)");
    require(std::regex_match(email,address),422,"Проверьте электронную почту.");
    auto password=field(j,"password",registration?8:1,128,false);
    auto existing=db.one("SELECT uid,passhash FROM customers WHERE email=?",{email});Json uid;
    if(registration){
        require(existing.is_null(),409,"Эта почта уже зарегистрирована.");
        uid=uuid();auto name=field(j,"name",1,80);
        db.insert("customers",{{"uid",uid},{"email",email},{"display_name",name},{"passhash",hashPassword(password,randomHex(16))},{"user_role","customer"}});
        res.status=201;
    }else{
        std::string expected=existing.is_null()?std::string(32,'0')+":"+std::string(64,'0'):existing.at("passhash").get<std::string>();
        bool matches=sameHash(hashPassword(password,expected.substr(0,32)),expected);
        require(matches&&!existing.is_null(),401,"Проверьте почту и пароль.");uid=existing.at("uid");
    }
    newSession(db,r,res,uid);return {{"ok",true}};
}
Json product(const Json& j){
    auto cat=field(j,"category",1,12);require(categories.contains(cat),422,"Выберите категорию.");
    return {{"category",cat},{"title",field(j,"title",1,160)},{"specs",field(j,"specs",1,250)},
            {"price",number(j,"price",1,10000000)},{"stock",number(j,"stock",0,1000000)},{"active",number(j,"active",0,1)}};
}
Json checkout(Database& db,const Json& uid,const Json& j){
    auto key=field(j,"request_key",36,36);static const std::regex uuidPattern("^[0-9a-fA-F]{8}(-[0-9a-fA-F]{4}){3}-[0-9a-fA-F]{12}$");
    require(std::regex_match(key,uuidPattern),422,"Неверный идентификатор запроса.");
    auto prior=db.one("SELECT oid FROM purchases WHERE uid=? AND request_key=?",{uid,key});
    if(!prior.is_null())return prior;
    auto who=field(j,"recipient",2,80),phone=field(j,"phone",7,32),address=field(j,"address",5,240);
    require(phone.find_first_not_of("0123456789 +()-")==std::string::npos&&std::count_if(phone.begin(),phone.end(),[](char c){return c>='0'&&c<='9';})>=7,422,"Проверьте телефон.");
    require(j.contains("items")&&j["items"].is_array()&&!j["items"].empty()&&j["items"].size()<=100,422,"Проверьте корзину.");
    auto oid=uuid();
    db.insert("purchases",{{"oid",oid},{"uid",uid},{"request_key",key},{"created_at",stamp()},{"recipient",who},{"phone",phone},{"address",address},{"order_status",statuses.front()}});
    std::map<std::string,std::pair<int,int>> lines;
    for(auto& item:j.at("items")){
        auto id=field(item,"pid",1,36);
        require(lines.emplace(id,std::make_pair(number(item,"quantity",1,99),number(item,"price",1,10000000))).second,422,"В корзине повторяется товар.");
    }
    for(auto& [pid,line]:lines){
        auto [qty,price]=line;
        auto n=db.exec("UPDATE products SET stock=stock-? WHERE pid=? AND active=1 AND stock>=? AND price=?",{qty,pid,qty,price});
        require(n==1,409,"Цена или остаток изменились. Проверьте корзину.");
        auto item=db.one("SELECT title FROM products WHERE pid=?",{pid});
        db.insert("purchase_items",{{"oid",oid},{"pid",pid},{"item_name",item.at("title")},{"unit_price",price},{"quantity",qty}});
    }
    return {{"oid",oid}};
}
Json orders(Database& db,const Json& uid=nullptr){
    std::string sql="SELECT * FROM purchases";Params args;
    if(!uid.is_null()){sql+=" WHERE uid=?";args.push_back(uid);}
    auto result=db.query(sql+" ORDER BY created_at DESC",args);
    for(auto& row:result){
        auto items=db.query("SELECT item_name,unit_price,quantity FROM purchase_items WHERE oid=? ORDER BY item_name",{row["oid"]});
        long long total=0;for(auto& i:items)total+=i["unit_price"].get<long long>()*i["quantity"].get<int>();
        row["items"]=std::move(items);row["total"]=total;row.erase("request_key");
    }
    return result;
}
Json editProduct(Database& db,const std::string& id,const Json& j){
    require(j.contains("previous")&&j.contains("current"),422,"Проверьте товар.");
    auto old=product(j.at("previous")),next=product(j.at("current"));
    Params args;std::string set,where;
    for(auto& [key,value]:next.items()){if(!set.empty())set+=",";set+=key+"=?";args.push_back(value);}
    args.push_back(id);
    for(auto& [key,value]:old.items()){where+=" AND "+key+"=?";args.push_back(value);}
    require(db.exec("UPDATE products SET "+set+" WHERE pid=?"+where,args)==1,409,"Товар изменился. Откройте его заново.");
    return {{"ok",true}};
}
std::string contactEmail(Database& db) {
    auto row = db.one("SELECT setting_value FROM shop_settings WHERE setting_key=?", {"feedback_email"});
    return row.is_null() ? "" : row.at("setting_value").get<std::string>();
}
bool mailAddress(const std::string& value) {
    // Limit envelope addresses to a single mailbox and shell-safe ASCII.
    static const std::regex pattern(R"(^[A-Za-z0-9][A-Za-z0-9_.+-]*@[A-Za-z0-9-]+(\.[A-Za-z0-9-]+)+$)");
    return value.size() <= 180 && std::regex_match(value, pattern);
}
bool directMail() {
    return mailAddress(setting("GREENSTORE_MAIL_FROM")) && fs::is_regular_file("mail/smtp.conf");
}
std::string mimeBody(const std::string& input) {
    static const std::string alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string output;
    unsigned column = 0;
    for (size_t i = 0; i < input.size(); i += 3) {
        unsigned n = static_cast<unsigned char>(input[i]) << 16;
        if (i+1 < input.size()) n |= static_cast<unsigned char>(input[i+1]) << 8;
        if (i+2 < input.size()) n |= static_cast<unsigned char>(input[i+2]);
        output += alphabet[(n >> 18) & 63];
        output += alphabet[(n >> 12) & 63];
        output += i+1 < input.size() ? alphabet[(n >> 6) & 63] : '=';
        output += i+2 < input.size() ? alphabet[n & 63] : '=';
        if ((column += 4) == 76) { output += "\r\n"; column = 0; }
    }
    return output + "\r\n";
}
void sendFeedback(const Request& req, const Json& data) {
    require(directMail(), 503, "Отправка с сайта пока не настроена. Напишите на почту магазина.");
    std::string recipient;
    { Database db; recipient = contactEmail(db); }
    require(mailAddress(recipient), 503, "Укажите адрес магазина в панели администратора.");
    const auto sender = setting("GREENSTORE_MAIL_FROM");
    const auto reply = field(data, "email", 3, 180);
    const auto subject = field(data, "subject", 1, 120);
    const auto body = field(data, "message", 1, 1800);
    require(mailAddress(reply), 422, "Проверьте адрес для ответа.");
    {
        static std::mutex guard;
        static std::map<std::string,std::chrono::steady_clock::time_point> recent;
        std::lock_guard<std::mutex> lock(guard);
        auto now = std::chrono::steady_clock::now();
        for (auto it=recent.begin(); it!=recent.end(); ) {
            if (now-it->second >= std::chrono::seconds(60)) it=recent.erase(it); else ++it;
        }
        require(recent.emplace(req.remote_addr, now).second, 429, "Следующее письмо можно отправить через минуту.");
    }
    // Only validated envelope addresses enter the command. The message travels on stdin.
    std::string args = " --disable --config mail/smtp.conf --silent --proto =smtp,smtps --ssl-reqd"
                       " --connect-timeout 6 --max-time 20 --upload-file - --mail-from " + sender + " --mail-rcpt " + recipient;
#ifdef _WIN32
    FILE* pipe = _popen(("%SystemRoot%\\System32\\curl.exe" + args).c_str(), "wb");
#else
    FILE* pipe = popen(("curl" + args).c_str(), "w");
#endif
    require(pipe != nullptr, 503, "Не удалось запустить почтовый транспорт.");
    const std::string message = "From: " + sender + "\r\nTo: " + recipient + "\r\nReply-To: " + reply +
        "\r\nSubject: Greenstore feedback\r\nMIME-Version: 1.0\r\nContent-Type: text/plain; charset=UTF-8"
        "\r\nContent-Transfer-Encoding: base64\r\n\r\n" + mimeBody(subject + "\r\n\r\n" + body);
    bool wrote = std::fwrite(message.data(), 1, message.size(), pipe) == message.size();
#ifdef _WIN32
    int status = _pclose(pipe);
#else
    int status = pclose(pipe);
#endif
    require(wrote && status == 0, 502, "Почтовый сервер не подтвердил приём письма. Можно написать на адрес магазина напрямую.");
}
Json saveContact(Database& db, const Json& data) {
    auto address = field(data, "email", 0, 180);
    require(address.empty() || mailAddress(address), 422, "Проверьте адрес почты.");
    db.exec("DELETE FROM shop_settings WHERE setting_key=?", {"feedback_email"});
    if (!address.empty())
        db.insert("shop_settings", {{"setting_key","feedback_email"},{"setting_value",address}});
    return {{"email",address}};
}
Json reviews(Database& db, const Request& req, const Json& data) {
    std::string pid = req.path.substr(std::string("/api/reviews/").size());
    require(!db.one("SELECT pid FROM products WHERE pid=? AND active=1", {pid}).is_null(), 404, "Товар не найден.");
    if (req.method == "POST") {
        auto uid = user(db, req).at("uid");
        int stars = number(data, "stars", 1, 5);
        auto body = field(data, "text", 1, 250);
        auto date = stamp();
        auto prior = db.one("SELECT uid FROM reviews WHERE pid=? AND uid=?", {pid,uid});
        if (prior.is_null()) {
            db.insert("reviews", {{"pid",pid},{"uid",uid},{"stars",stars},{"review_text",body},{"review_date",date}});
        } else {
            db.exec("UPDATE reviews SET stars=?,review_text=?,review_date=? WHERE pid=? AND uid=?",
                    {stars,body,date,pid,uid});
        }
        return {{"ok",true}};
    }
    require(req.method == "GET", 405, "Метод не поддерживается.");
    auto list = db.query("SELECT c.display_name,r.stars,r.review_text,r.review_date,r.uid FROM reviews AS r "
                    "INNER JOIN customers AS c ON r.uid=c.uid WHERE r.pid=? ORDER BY r.review_date DESC", {pid});
    auto viewer = user(db, req, true);
    for (auto& row : list) {
        row["mine"] = !viewer.is_null() && viewer["uid"] == row["uid"];
        row.erase("uid");
    }
    return list;
}
Json adminRoute(Database& db,const Request& r,Response& res,const Json& j){
    auto actor=user(db,r,false,true);
    if(r.path=="/api/admin/contact" && r.method=="PUT") return saveContact(db,j);
    if(r.path=="/api/admin"&&r.method=="GET")return {{"products",db.query("SELECT * FROM products ORDER BY pid")},{"users",db.query("SELECT uid,email,display_name,user_role FROM customers ORDER BY email")},{"orders",orders(db)},{"statuses",statuses}};
    if(r.path=="/api/admin/products"&&r.method=="POST"){
        auto row=product(j);row["pid"]=uuid();db.insert("products",row);res.status=201;return {{"pid",row["pid"]}};
    }
    auto slash=r.path.rfind('/');std::string route=r.path.substr(0,slash),id=r.path.substr(slash+1);
    if(r.method=="PUT"&&route=="/api/admin/products")return editProduct(db,id,j);
    if(r.method=="PUT"&&route=="/api/admin/orders"){
        auto next=field(j,"status",1,20);auto it=std::find(statuses.begin()+1,statuses.end(),next);
        require(it!=statuses.end(),422,"Недопустимый статус.");
        require(db.exec("UPDATE purchases SET order_status=? WHERE oid=? AND order_status=?",{next,id,*(it-1)})==1,409,"Статус уже изменился. Обновите список заказов.");
        return {{"ok",true}};
    }
    if(r.method=="PUT"&&route=="/api/admin/users"){
        auto role=field(j,"role",1,12);
        require(actor["uid"]!=id&&(role=="customer"||role=="admin"),422,"Выберите другого пользователя и допустимую роль.");
        require(db.exec("UPDATE customers SET user_role=? WHERE uid=?",{role,id})==1,404,"Пользователь не найден.");
        return {{"ok",true}};
    }
    throw Error(404,"Раздел не найден.");
}
Json dispatch(Database& db,const Request& r,Response& res,const Json& j){
    if(r.path.rfind("/api/admin",0)==0)return adminRoute(db,r,res,j);
    if(r.path.rfind("/api/reviews/",0)==0) return reviews(db,r,j);
    if(r.method=="GET"){
        if(r.path=="/api/catalog")return {{"categories",categories},{"products",db.query("SELECT * FROM products WHERE active=1 ORDER BY pid")},
            {"ratings",db.query("SELECT pid,COUNT(*) AS votes,SUM(stars) AS points FROM reviews GROUP BY pid")},
            {"contact",contactEmail(db)},{"smtp",directMail()}};
        if(r.path=="/api/me")return user(db,r,true);
        if(r.path=="/api/orders")return orders(db,user(db,r)["uid"]);
    }else if(r.method=="POST"){
        if(r.path=="/api/login"||r.path=="/api/register")return authenticate(db,r,res,j,r.path=="/api/register");
        if(r.path=="/api/logout"){
            db.exec("DELETE FROM sessions WHERE token_hash=?",{sessionKey(r)});
            res.set_header("Set-Cookie",cookie("",0));return {{"ok",true}};
        }
        if(r.path=="/api/orders"){res.status=201;return checkout(db,user(db,r)["uid"],j);}
    }
    throw Error(404,"Страница не найдена.");
}
void api(const Request& r,Response& res){
    static std::mutex changes;
    auto reply=[&](const Json& j){res.set_content(j.dump(),"application/json; charset=utf-8");};
    res.set_header("Cache-Control","no-store");
    try{
        bool write=r.method!="GET";
        if(write)require(r.get_header_value("X-Greenstore")=="1",403,"Обновите страницу и повторите действие.");
        Json j=Json::object();
        if(!r.body.empty()){
            j=Json::parse(r.body,nullptr,false);
            require(j.is_object(),422,"Неверный формат запроса.");
        }
        if (r.path == "/api/feedback" && r.method == "POST") {
            sendFeedback(r, j);
            reply({{"ok",true}});
            return;
        }
        std::unique_lock<std::mutex> lock(changes,std::defer_lock);if(write)lock.lock();
        Database db(defaultEngine(),write);
        auto result=dispatch(db,r,res,j);db.commit();reply(result);
    }catch(const Error& e){
        res.headers.erase("Set-Cookie");res.status=e.status;reply({{"detail",e.what()}});
    }catch(const std::exception& e){
        std::cerr<<"Store error: "<<e.what()<<"\n";
        res.headers.erase("Set-Cookie");res.status=500;reply({{"detail","Не удалось выполнить операцию."}});
    }
}
}
int runStore(int port){
#ifndef _WIN32
    std::signal(SIGPIPE, SIG_IGN);
#endif
    httplib::Server server;
    server.set_payload_max_length(65536);
    server.set_default_headers({{"X-Content-Type-Options","nosniff"},{"Referrer-Policy","same-origin"},
        {"Content-Security-Policy","default-src 'self'; img-src 'self' https:; frame-ancestors 'none'; object-src 'none'; base-uri 'none'; form-action 'self'"}});
    if(!server.set_mount_point("/static","static"))throw std::runtime_error("Папка static не найдена.");
    server.Get("/",[](const Request&,Response& res){res.set_file_content("static/index.html","text/html; charset=utf-8");});
    server.Get(R"(/api/.*)",api);server.Post(R"(/api/.*)",api);server.Put(R"(/api/.*)",api);
    auto host=setting("GREENSTORE_HOST","127.0.0.1");
    std::cout<<"Greenstore: http://"<<host<<":"<<port<<" ("<<defaultEngine()<<")"<<std::endl;
    return server.listen(host,port)?0:1;
}
