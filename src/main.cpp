#include "db.hpp"
#include "shop.hpp"
#include <algorithm>
#include <cctype>
#include <iostream>
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#endif
int main(int argc,char** argv){
#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8);SetConsoleCP(CP_UTF8);
#endif
    try{
        const std::string command=argc>1?argv[1]:"serve";
        if(command=="migrate"){migrate(argc>2?argv[2]:"access");std::cout<<"Перенос завершён.\n";return 0;}
        initialize();
        if(command=="init"){std::cout<<"База готова.\n";return 0;}
        if(command=="admin"){
            std::string email;
            if(argc>2)email=argv[2];else{std::cout<<"Email: ";std::getline(std::cin,email);}
            std::transform(email.begin(),email.end(),email.begin(),[](unsigned char c){return char(std::tolower(c));});
            Database db(defaultEngine(),true);
            if(!db.exec("UPDATE customers SET user_role=? WHERE email=?",{"admin",email}))throw std::runtime_error("Сначала зарегистрируйте этот email в магазине.");
            db.commit();std::cout<<"Роль назначена. Обновите страницу.\n";return 0;
        }
        if(command!="serve")throw std::runtime_error("Команды: serve, init, admin [email], migrate [access|sqlite]");
        return runStore(std::stoi(setting("GREENSTORE_PORT","8000")));
    }catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}
}
