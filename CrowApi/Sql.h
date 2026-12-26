#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include <SQLiteCpp/SQLiteCpp.h>

#include "ApiError.h"

// Small helpers shared by the services. Every value reaches SQLite as a bound
// parameter; only SQL written in this program is ever concatenated.
namespace sql
{
    using Value = std::variant<std::nullptr_t, std::int64_t, double, std::string>;

    template <typename T>
    Value orNull(const std::optional<T>& value)
    {
        return value ? Value(*value) : Value(nullptr);
    }

    struct Page
    {
        std::int64_t limit = 50;
        std::int64_t offset = 0;
    };

    // Conditions joined with AND, together with the values they use.
    class Filter
    {
    public:
        void add(const std::string& condition);
        void add(const std::string& condition, Value value);
        void add(const std::string& condition, Value first, Value second);

        template <typename T>
        void addIf(const std::string& condition, const std::optional<T>& value)
        {
            if (value) add(condition, Value(*value));
        }

        const std::string& where() const { return where_; }
        const std::vector<Value>& values() const { return values_; }

    private:
        std::string where_ = "1 = 1";
        std::vector<Value> values_;
    };

    // Returns the number of rows changed.
    int execute(SQLite::Database& db, const std::string& statement, const std::vector<Value>& values);

    // Returns the id of the new row.
    std::int64_t insert(SQLite::Database& db, const std::string& statement, const std::vector<Value>& values);

    // The select statements below are complete queries. Filters and ordering refer
    // to their output columns, which are also the keys of the resulting JSON.
    std::optional<Json> findOne(SQLite::Database& db, const std::string& select, const Filter& filter);

    // Throws a 404 ApiError when there is no such row.
    Json getById(SQLite::Database& db, const std::string& select, const std::string& resource, std::int64_t id);

    Json listAll(SQLite::Database& db, const std::string& select, const Filter& filter, const std::string& orderBy);

    // {"data": [...], "pagination": {"limit", "offset", "total"}}
    Json listPage(SQLite::Database& db, const std::string& select, const Filter& filter,
                  const std::string& orderBy, const Page& page);
}
