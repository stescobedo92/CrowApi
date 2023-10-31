#include "CrowApi.h"

using namespace std;

int main()
{
    crow::SimpleApp app;

    OfficeFlow office;

    CROW_ROUTE(app, "/input").methods("POST"_method)
        ([&office](const crow::request& req) {
        return office.handleEntrance();
    });

    CROW_ROUTE(app, "/output").methods("POST"_method)
        ([&office](const crow::request& req) {
        return office.handleDeparture();
    });

    CROW_ROUTE(app, "/department/<string>").methods("POST"_method)
        ([&office](const crow::request& req, std::string department) {
        return office.handleDepartment(department);
    });
        
    app.port(8080).multithreaded().run();

	return 0;
}
