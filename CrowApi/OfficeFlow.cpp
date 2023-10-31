#include "OfficeFlow.h"

crow::json::wvalue OfficeFlow::handleEntrance()
{
	const std::string entry = "Entrada registrada en " + getCurrentTime();
	saveToDeptFile(entry);
	crow::json::wvalue response;
	response["message"] = entry;
	
	return response;
}

crow::json::wvalue OfficeFlow::handleDeparture()
{
	const std::string departure = "Salida registrada en " + getCurrentTime();
	saveToDeptFile(departure);
	crow::json::wvalue response;
	response["message"] = departure;

	return response;
}

crow::json::wvalue OfficeFlow::handleDepartment(const std::string& department)
{
	const std::string deptInfo = "Operación en el departamento: " + department + " registrada en " + getCurrentTime();
	saveToDeptFile(deptInfo);
	crow::json::wvalue response;
	response["message"] = deptInfo;

	return response;
}

const std::string OfficeFlow::getCurrentTime()
{
	std::time_t currentTime = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
	std::stringstream ss;
	ss << std::put_time(std::localtime(&currentTime), "%F %T");

	return ss.str();
}

void OfficeFlow::saveToDeptFile(const std::string& data)
{
	std::ofstream deptFile("depto.txt", std::ios::app);
	if (deptFile.is_open()) {
		deptFile << data << std::endl;
		deptFile.close();
	}
}
