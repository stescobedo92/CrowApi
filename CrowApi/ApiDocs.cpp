#include "ApiDocs.h"

#include <memory>
#include <optional>
#include <utility>
#include <vector>

namespace
{
    using nlohmann::json;
    using swaggercpp::HttpMethod;
    using swaggercpp::Parameter;
    using swaggercpp::ParameterLocation;
    using swaggercpp::Schema;
    using swaggercpp::SchemaPtr;

    // --- Schemas ---------------------------------------------------------------

    SchemaPtr typed(const std::string& type, json example = nullptr)
    {
        auto schema = std::make_shared<Schema>();
        schema->type = type;
        if (!example.is_null()) schema->example = std::move(example);
        return schema;
    }

    SchemaPtr text(const std::string& example) { return typed("string", example); }
    SchemaPtr integer(int example) { return typed("integer", example); }
    SchemaPtr number(double example) { return typed("number", example); }
    SchemaPtr boolean(bool example) { return typed("boolean", example); }

    SchemaPtr formatted(const std::string& format, const std::string& example)
    {
        auto schema = text(example);
        schema->format = format;
        return schema;
    }

    SchemaPtr date(const std::string& example) { return formatted("date", example); }
    SchemaPtr timestamp() { return formatted("date-time", "2026-12-23T08:01:12-06:00"); }

    SchemaPtr oneOf(const std::vector<std::string>& values)
    {
        auto schema = text(values.front());
        for (const auto& value : values) schema->enum_values.emplace_back(value);
        schema->enum_defined = true;
        return schema;
    }

    SchemaPtr nullable(SchemaPtr schema)
    {
        schema->types = {*schema->type, "null"};
        schema->type.reset();
        return schema;
    }

    SchemaPtr arrayOf(SchemaPtr items)
    {
        auto schema = typed("array");
        schema->items = std::move(items);
        return schema;
    }

    SchemaPtr schemaRef(const std::string& name)
    {
        auto schema = std::make_shared<Schema>();
        schema->ref = "#/components/schemas/" + name;
        return schema;
    }

    using Fields = std::vector<std::pair<std::string, SchemaPtr>>;

    SchemaPtr object(const Fields& required, const Fields& optional = {})
    {
        auto schema = typed("object");
        for (const auto& [name, field] : required)
        {
            schema->properties.emplace(name, field);
            schema->required.push_back(name);
        }
        for (const auto& [name, field] : optional) schema->properties.emplace(name, field);
        return schema;
    }

    SchemaPtr pageOf(const std::string& name)
    {
        return object({{"data", arrayOf(schemaRef(name))}, {"pagination", schemaRef("Pagination")}});
    }

    SchemaPtr listOf(const std::string& name)
    {
        return object({{"data", arrayOf(schemaRef(name))}});
    }

    std::map<std::string, SchemaPtr> buildSchemas()
    {
        const auto units = [] { return oneOf({"kg", "g", "l", "ml", "unit", "box"}); };
        const auto statuses = [] { return oneOf({"quarantine", "approved", "rejected"}); };

        const Fields batchFields = {
            {"id", integer(1)}, {"product_id", integer(1)}, {"product_name", text("Plain yogurt 1 kg")},
            {"department_id", integer(1)}, {"lot_code", text("YOG-2026-12-A")}, {"quantity", number(120.5)},
            {"unit", units()}, {"production_date", date("2026-12-20")}, {"expiration_date", date("2027-01-15")},
            {"expired", boolean(false)}, {"status", statuses()}, {"created_at", timestamp()}};
        Fields expiringFields = batchFields;
        expiringFields.emplace_back("days_left", integer(5));

        return {
            {"Error", object({{"error", object(
                {{"code", text("validation_error")}, {"message", text("Some fields have invalid values")}},
                {{"details", arrayOf(object({{"field", text("name")}, {"message", text("is required")}}))}})}})},
            {"Pagination", object({{"limit", integer(50)}, {"offset", integer(0)}, {"total", integer(1)}})},
            {"Health", object({{"status", text("ok")}})},
            {"LoginInput", object({{"username", text("docs-admin")}, {"password", text("docs admin password")}})},
            {"Message", object({{"message", text("Entry registered at 2026-12-23 08:01:12")}})},

            {"DepartmentInput", object(
                {{"name", text("Dairy")}},
                {{"description", nullable(text("Yogurt and cheese production"))}})},
            {"Department", object({
                {"id", integer(1)}, {"name", text("Dairy")},
                {"description", nullable(text("Yogurt and cheese production"))}, {"created_at", timestamp()}})},
            {"DepartmentSummary", object({
                {"department", object({{"id", integer(1)}, {"name", text("Dairy")}})},
                {"employees", object({{"total", integer(12)}, {"working", integer(11)}, {"present", integer(8)}})},
                {"products", object({{"total", integer(6)}, {"low_stock", integer(1)}})},
                {"batches", object({
                    {"quarantine", integer(2)}, {"approved", integer(9)}, {"rejected", integer(1)},
                    {"past_expiration", integer(0)}, {"expiring_in_7_days", integer(3)}})},
                {"quality_checks", object({
                    {"total", integer(10)}, {"approved", integer(9)}, {"rejected", integer(1)},
                    {"approval_rate", nullable(number(90.0))}})},
                {"generated_at", timestamp()}})},

            {"EmployeeInput", object(
                {{"department_id", integer(1)}, {"code", text("EMP-001")}, {"full_name", text("Ana Torres")},
                 {"position", text("Quality inspector")}},
                {{"active", boolean(true)}})},
            {"Employee", object({
                {"id", integer(1)}, {"department_id", integer(1)}, {"department_name", text("Dairy")},
                {"code", text("EMP-001")}, {"full_name", text("Ana Torres")},
                {"position", text("Quality inspector")}, {"active", boolean(true)}, {"created_at", timestamp()}})},
            {"Attendance", object({
                {"id", integer(1)}, {"employee_id", integer(1)}, {"employee_name", text("Ana Torres")},
                {"department_id", integer(1)}, {"check_in", timestamp()}, {"check_out", nullable(timestamp())},
                {"worked_minutes", nullable(integer(480))}})},

            {"ProductInput", object(
                {{"department_id", integer(1)}, {"sku", text("YOG-NAT-1KG")}, {"name", text("Plain yogurt 1 kg")},
                 {"category", text("Yogurts")}, {"unit", units()}, {"min_stock", number(50)}},
                {{"min_temperature_c", nullable(number(2))}, {"max_temperature_c", nullable(number(6))}})},
            {"Product", object({
                {"id", integer(1)}, {"department_id", integer(1)}, {"sku", text("YOG-NAT-1KG")},
                {"name", text("Plain yogurt 1 kg")}, {"category", text("Yogurts")}, {"unit", units()},
                {"min_stock", number(50)}, {"available_stock", number(120.5)},
                {"min_temperature_c", nullable(number(2))}, {"max_temperature_c", nullable(number(6))},
                {"created_at", timestamp()}})},

            {"BatchInput", object(
                {{"product_id", integer(1)}, {"lot_code", text("YOG-2026-12-A")}, {"quantity", number(120.5)},
                 {"production_date", date("2026-12-20")}, {"expiration_date", date("2027-01-15")}},
                {{"employee_id", nullable(integer(1))}})},
            {"Batch", object(batchFields)},
            {"ExpiringBatch", object(expiringFields)},

            {"MovementInput", object(
                {{"type", oneOf({"out", "in", "waste"})}, {"quantity", number(20)}},
                {{"employee_id", nullable(integer(1))}, {"reason", nullable(text("Order 4512"))}})},
            {"Movement", object({
                {"id", integer(2)}, {"batch_id", integer(1)}, {"employee_id", nullable(integer(1))},
                {"type", oneOf({"out", "in", "waste"})}, {"quantity", number(20)}, {"balance", number(100.5)},
                {"reason", nullable(text("Order 4512"))}, {"created_at", timestamp()}})},

            {"QualityCheckInput", object(
                {{"inspector_id", integer(1)}, {"temperature_c", number(4.2)}, {"packaging_ok", boolean(true)},
                 {"label_ok", boolean(true)}},
                {{"notes", nullable(text("Sample of 5 units"))}})},
            {"QualityCheck", object({
                {"id", integer(1)}, {"batch_id", integer(1)}, {"inspector_id", integer(1)},
                {"inspector_name", text("Ana Torres")}, {"temperature_c", number(4.2)},
                {"packaging_ok", boolean(true)}, {"label_ok", boolean(true)}, {"result", oneOf({"approved", "rejected"})},
                {"failures", arrayOf(oneOf({"temperature_out_of_range", "packaging", "label", "expired"}))},
                {"notes", nullable(text("Sample of 5 units"))}, {"created_at", timestamp()}})},

            {"Activity", object({
                {"id", integer(1)}, {"kind", oneOf({"input", "output", "department"})},
                {"department", nullable(text("Dairy"))},
                {"message", text("Entry registered at 2026-12-23 08:01:12")}, {"created_at", timestamp()}})},
        };
    }

    // --- Operations --------------------------------------------------------------

    Parameter parameter(ParameterLocation in, const std::string& name, SchemaPtr schema, const std::string& description)
    {
        Parameter result;
        result.in = in;
        result.name = name;
        result.required = in == ParameterLocation::path;
        result.schema = std::move(schema);
        result.description = description;
        return result;
    }

    // Without an example, so that Swagger UI does not fill the filters in.
    Parameter query(const std::string& name, SchemaPtr schema, const std::string& description)
    {
        schema->example.reset();
        return parameter(ParameterLocation::query, name, std::move(schema), description);
    }

    std::vector<Parameter> withPaging(std::vector<Parameter> parameters = {})
    {
        auto limit = integer(50);
        limit->default_value = 50;
        limit->minimum = 1;
        limit->maximum = 200;
        auto offset = integer(0);
        offset->default_value = 0;
        offset->minimum = 0;
        parameters.push_back(query("limit", limit, "Maximum number of results"));
        parameters.push_back(query("offset", offset, "Number of results to skip"));
        return parameters;
    }

    std::map<std::string, swaggercpp::MediaType> jsonContent(SchemaPtr schema)
    {
        swaggercpp::MediaType media;
        media.schema = std::move(schema);
        return {{"application/json", media}};
    }

    swaggercpp::Response response(const std::string& description, SchemaPtr schema = nullptr)
    {
        swaggercpp::Response result;
        result.description = description;
        if (schema) result.content = jsonContent(std::move(schema));
        return result;
    }

    struct Endpoint
    {
        HttpMethod method;
        std::string path;
        std::string tag;
        std::string operationId;
        std::string summary;
        int status;
        SchemaPtr result;
        std::vector<int> errors = {};
        std::string input = {};
        std::vector<Parameter> parameters = {};
        std::string description = {};
        bool deprecated = false;
    };

    void add(swaggercpp::Document& document, Endpoint endpoint)
    {
        swaggercpp::Operation operation;
        operation.tags = {endpoint.tag};
        operation.operation_id = endpoint.operationId;
        operation.summary = endpoint.summary;
        operation.deprecated = endpoint.deprecated;
        if (!endpoint.description.empty()) operation.description = endpoint.description;

        if (endpoint.path.find("{id}") != std::string::npos)
        {
            operation.parameters.push_back(parameter(ParameterLocation::path, "id", integer(1), "Identifier"));
        }
        for (auto& item : endpoint.parameters) operation.parameters.push_back(std::move(item));

        if (!endpoint.input.empty())
        {
            swaggercpp::RequestBody body;
            body.required = true;
            body.content = jsonContent(schemaRef(endpoint.input));
            operation.request_body = std::move(body);
        }

        const char* success = endpoint.status == 201 ? "Created" : endpoint.status == 204 ? "Deleted" : "OK";
        operation.responses.emplace(std::to_string(endpoint.status), response(success, endpoint.result));
        for (const int status : endpoint.errors)
        {
            const char* reason = status == 400 ? "Invalid data"
                               : status == 404 ? "Not found"
                                               : "Conflict with the current state";
            operation.responses.emplace(std::to_string(status), response(reason, schemaRef("Error")));
        }

        document.paths[endpoint.path].operations.emplace(endpoint.method, std::move(operation));
    }

    void addStaff(swaggercpp::Document& document)
    {
        const std::string departments = "Departments";
        add(document, {HttpMethod::get, "/api/v1/departments", departments, "listDepartments",
            "List departments", 200, pageOf("Department"), {400}, "", withPaging()});
        add(document, {HttpMethod::post, "/api/v1/departments", departments, "createDepartment",
            "Create a department", 201, schemaRef("Department"), {400, 409}, "DepartmentInput"});
        add(document, {HttpMethod::get, "/api/v1/departments/{id}", departments, "getDepartment",
            "Get a department", 200, schemaRef("Department"), {404}});
        add(document, {HttpMethod::put, "/api/v1/departments/{id}", departments, "updateDepartment",
            "Replace a department", 200, schemaRef("Department"), {400, 404, 409}, "DepartmentInput"});
        add(document, {HttpMethod::delete_, "/api/v1/departments/{id}", departments, "deleteDepartment",
            "Delete a department that has no employees or products", 204, nullptr, {404, 409}});
        add(document, {HttpMethod::get, "/api/v1/departments/{id}/summary", departments, "getDepartmentSummary",
            "Current state of a department", 200, schemaRef("DepartmentSummary"), {404}, "", {},
            "Staff present, products running low, batches by status and quality results."});

        const std::string employees = "Employees";
        add(document, {HttpMethod::get, "/api/v1/employees", employees, "listEmployees",
            "List employees", 200, pageOf("Employee"), {400}, "",
            withPaging({query("department_id", integer(1), "Only those in this department"),
                        query("active", boolean(true), "true: active employees; false: inactive ones")})});
        add(document, {HttpMethod::post, "/api/v1/employees", employees, "createEmployee",
            "Create an employee", 201, schemaRef("Employee"), {400, 409}, "EmployeeInput"});
        add(document, {HttpMethod::get, "/api/v1/employees/{id}", employees, "getEmployee",
            "Get an employee", 200, schemaRef("Employee"), {404}});
        add(document, {HttpMethod::put, "/api/v1/employees/{id}", employees, "updateEmployee",
            "Replace an employee", 200, schemaRef("Employee"), {400, 404, 409}, "EmployeeInput", {},
            "To deactivate someone and keep their history, send active: false."});
        add(document, {HttpMethod::delete_, "/api/v1/employees/{id}", employees, "deleteEmployee",
            "Delete an employee with no history", 204, nullptr, {404, 409}});

        const std::string attendance = "Attendance";
        add(document, {HttpMethod::post, "/api/v1/employees/{id}/check-in", attendance, "checkIn",
            "Check an employee in", 201, schemaRef("Attendance"), {404, 409}});
        add(document, {HttpMethod::post, "/api/v1/employees/{id}/check-out", attendance, "checkOut",
            "Check an employee out", 200, schemaRef("Attendance"), {404, 409}});
        add(document, {HttpMethod::get, "/api/v1/attendance", attendance, "listAttendance",
            "List check-ins and check-outs", 200, pageOf("Attendance"), {400}, "",
            withPaging({query("employee_id", integer(1), "Only those of this employee"),
                        query("department_id", integer(1), "Only those in this department"),
                        query("date", date("2026-12-23"), "Check-in date"),
                        query("open", boolean(true), "true: people still inside; false: finished shifts")})});
    }

    void addInventory(swaggercpp::Document& document)
    {
        const std::string products = "Products";
        add(document, {HttpMethod::get, "/api/v1/products", products, "listProducts",
            "List products with their available stock", 200, pageOf("Product"), {400}, "",
            withPaging({query("department_id", integer(1), "Only those in this department"),
                        query("category", text("Yogurts"), "Only those in this category")})});
        add(document, {HttpMethod::post, "/api/v1/products", products, "createProduct",
            "Create a product", 201, schemaRef("Product"), {400, 409}, "ProductInput"});
        add(document, {HttpMethod::get, "/api/v1/products/{id}", products, "getProduct",
            "Get a product", 200, schemaRef("Product"), {404}});
        add(document, {HttpMethod::put, "/api/v1/products/{id}", products, "updateProduct",
            "Replace a product", 200, schemaRef("Product"), {400, 404, 409}, "ProductInput"});
        add(document, {HttpMethod::delete_, "/api/v1/products/{id}", products, "deleteProduct",
            "Delete a product that has no batches", 204, nullptr, {404, 409}});

        const std::string batches = "Batches";
        add(document, {HttpMethod::get, "/api/v1/batches", batches, "listBatches",
            "List batches", 200, pageOf("Batch"), {400}, "",
            withPaging({query("product_id", integer(1), "Only those of this product"),
                        query("status", oneOf({"quarantine", "approved", "rejected"}), "Only those with this status"),
                        query("expired", boolean(false), "true: expired batches; false: the rest")})});
        add(document, {HttpMethod::post, "/api/v1/batches", batches, "createBatch",
            "Register a new batch", 201, schemaRef("Batch"), {400, 409}, "BatchInput", {},
            "The batch stays in quarantine until it passes a quality check."});
        add(document, {HttpMethod::get, "/api/v1/batches/{id}", batches, "getBatch",
            "Get a batch", 200, schemaRef("Batch"), {404}});
        add(document, {HttpMethod::get, "/api/v1/batches/{id}/movements", batches, "listMovements",
            "Stock history of a batch", 200, pageOf("Movement"), {400, 404}, "", withPaging()});
        add(document, {HttpMethod::post, "/api/v1/batches/{id}/movements", batches, "createMovement",
            "Record stock in, stock out or waste", 201, schemaRef("Movement"), {400, 404, 409}, "MovementInput", {},
            "Stock can only go out of an approved batch that has not expired. Waste is always accepted."});

        const std::string quality = "Quality";
        add(document, {HttpMethod::get, "/api/v1/batches/{id}/quality-checks", quality, "listQualityChecks",
            "Quality checks of a batch", 200, pageOf("QualityCheck"), {400, 404}, "", withPaging()});
        add(document, {HttpMethod::post, "/api/v1/batches/{id}/quality-checks", quality, "createQualityCheck",
            "Record a quality check", 201, schemaRef("QualityCheck"), {400, 404, 409}, "QualityCheckInput", {},
            "The result is worked out from the product temperature, packaging, label and expiration date, "
            "and updates the status of the batch."});

        const std::string reports = "Reports";
        add(document, {HttpMethod::get, "/api/v1/reports/low-stock", reports, "getLowStock",
            "Products below their minimum stock", 200, listOf("Product"), {400}, "",
            {query("department_id", integer(1), "Only those in this department")}});
        auto days = integer(7);
        days->default_value = 7;
        days->minimum = 0;
        days->maximum = 365;
        add(document, {HttpMethod::get, "/api/v1/reports/expiring", reports, "getExpiring",
            "Batches in stock that have expired or are about to", 200, listOf("ExpiringBatch"), {400}, "",
            {query("days", days, "How many days ahead to look"),
             query("department_id", integer(1), "Only those in this department")}});
    }

    void addOther(swaggercpp::Document& document)
    {
        add(document, {HttpMethod::get, "/health", "System", "getHealth",
            "Tell whether the API is responding", 200, schemaRef("Health")});

        const std::string legacy = "Quick log";
        add(document, {HttpMethod::post, "/input", legacy, "registerInput",
            "Log an entry without identifying the employee", 200, schemaRef("Message"), {}, "", {}, "", true});
        add(document, {HttpMethod::post, "/output", legacy, "registerOutput",
            "Log an exit without identifying the employee", 200, schemaRef("Message"), {}, "", {}, "", true});
        add(document, {HttpMethod::post, "/department/{name}", legacy, "registerDepartmentOperation",
            "Log an operation in a department", 200, schemaRef("Message"), {}, "",
            {parameter(ParameterLocation::path, "name", text("Dairy"), "Department name")}, "", true});
        add(document, {HttpMethod::get, "/api/v1/activity", legacy, "listActivity",
            "Quick log history", 200, pageOf("Activity"), {400}, "", withPaging()});
    }
}

swaggercpp::Document buildApiDocument(const std::string& serverUrl)
{
    swaggercpp::Document document;
    document.version = swaggercpp::SpecificationVersion::openapi_3_1;
    document.openapi = "3.1.0";
    document.info.title = "CrowApi";
    document.info.version = "1.0.0";
    document.info.description =
        "Management of a department in a food company: staff, attendance, "
        "products, batches, stock and quality.";

    swaggercpp::Server server;
    server.url = serverUrl;
    document.servers.push_back(std::move(server));

    for (const char* name : {"Departments", "Employees", "Attendance", "Products", "Batches", "Quality",
                             "Reports", "Quick log", "System"})
    {
        swaggercpp::Tag tag;
        tag.name = name;
        document.tags.push_back(std::move(tag));
    }

    swaggercpp::SecurityScheme bearer;
    bearer.type = "http";
    bearer.scheme = "bearer";
    bearer.description = "Access token from POST /api/v1/auth/login";
    document.components.security_schemes.emplace("bearerAuth", std::move(bearer));
    document.security.push_back({{"bearerAuth", {}}});
    document.security_defined = true;

    document.components.schemas = buildSchemas();
    addStaff(document);
    addInventory(document);
    addOther(document);

    const auto open = [&](HttpMethod method, const std::string& path, const std::string& id, const std::string& summary) {
        add(document, {method, path, "Authentication", id, summary, 200, schemaRef("Health")});
        auto& operation = document.paths[path].operations[method];
        operation.security_defined = true;
        operation.responses["200"].content.clear();
    };
    swaggercpp::Tag authTag;
    authTag.name = "Authentication";
    document.tags.insert(document.tags.begin(), std::move(authTag));
    open(HttpMethod::post, "/api/v1/auth/login", "login", "Sign in");
    {
        swaggercpp::RequestBody body;
        body.required = true;
        body.content = jsonContent(schemaRef("LoginInput"));
        document.paths["/api/v1/auth/login"].operations[HttpMethod::post].request_body = std::move(body);
    }
    open(HttpMethod::post, "/api/v1/auth/mfa", "completeMfa", "Finish a sign-in that requires MFA");
    open(HttpMethod::post, "/api/v1/auth/refresh", "refresh", "Rotate the refresh token");
    add(document, {HttpMethod::post, "/api/v1/auth/password-reset", "Authentication", "completePasswordReset", "Set a new password with a reset token", 204, nullptr});
    document.paths["/api/v1/auth/password-reset"].operations[HttpMethod::post].security_defined = true;
    add(document, {HttpMethod::post, "/api/v1/auth/logout", "Authentication", "logout", "Revoke the current session", 204, nullptr});
    add(document, {HttpMethod::post, "/api/v1/auth/logout-all", "Authentication", "logoutAll", "Revoke every session", 204, nullptr});
    add(document, {HttpMethod::get, "/api/v1/auth/me", "Authentication", "getMe", "Current account", 200, schemaRef("Health")});
    add(document, {HttpMethod::post, "/api/v1/auth/password", "Authentication", "changePassword", "Change the password", 200, schemaRef("Health")});
    add(document, {HttpMethod::get, "/api/v1/auth/sessions", "Authentication", "listSessions", "List active sessions", 200, schemaRef("Health")});
    add(document, {HttpMethod::delete_, "/api/v1/auth/sessions/{id}", "Authentication", "revokeSession", "Revoke one session", 204, nullptr});
    add(document, {HttpMethod::post, "/api/v1/auth/mfa/setup", "Authentication", "beginMfa", "Start MFA enrollment", 200, schemaRef("Health")});
    add(document, {HttpMethod::post, "/api/v1/auth/mfa/confirm", "Authentication", "confirmMfa", "Confirm MFA enrollment", 200, schemaRef("Health")});
    add(document, {HttpMethod::post, "/api/v1/auth/mfa/disable", "Authentication", "disableMfa", "Turn MFA off", 204, nullptr});
    add(document, {HttpMethod::post, "/api/v1/auth/recovery-codes", "Authentication", "rotateRecoveryCodes", "Replace recovery codes", 200, schemaRef("Health")});
    add(document, {HttpMethod::get, "/api/v1/users", "Users", "listUsers", "List accounts", 200, schemaRef("Health"), {400}, "", withPaging()});
    add(document, {HttpMethod::post, "/api/v1/users", "Users", "createUser", "Create an account", 201, schemaRef("Health"), {400, 409}});
    add(document, {HttpMethod::put, "/api/v1/users/{id}", "Users", "updateUser", "Change a role or deactivate an account", 200, schemaRef("Health"), {400, 404}});
    add(document, {HttpMethod::post, "/api/v1/users/{id}/password-reset", "Users", "issuePasswordReset", "Issue a one-time reset token", 200, schemaRef("Health"), {404}});
    add(document, {HttpMethod::get, "/api/v1/audit", "Users", "listAudit", "Read the audit log", 200, schemaRef("Health"), {400}, "", withPaging()});
    swaggercpp::Tag usersTag;
    usersTag.name = "Users";
    document.tags.push_back(std::move(usersTag));

    document.paths["/health"].operations[HttpMethod::get].security_defined = true;
    return document;
}
