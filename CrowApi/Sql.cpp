#include "Sql.h"

#include <set>
#include <type_traits>

namespace
{
    void bindAll(SQLite::Statement& statement, const std::vector<sql::Value>& values)
    {
        int index = 1;
        for (const auto& value : values)
        {
            std::visit([&](const auto& content) {
                if constexpr (std::is_same_v<std::decay_t<decltype(content)>, std::nullptr_t>)
                {
                    statement.bind(index);
                }
                else
                {
                    statement.bind(index, content);
                }
            }, value);
            ++index;
        }
    }

    // SQLite has no boolean or array types, so these columns are converted by name.
    Json columnToJson(const SQLite::Column& column, const std::string& name)
    {
        static const std::set<std::string> booleans = {
            "active", "expired", "label_ok", "packaging_ok", "must_change_password", "mfa_enabled", "revoked"};

        if (column.isNull()) return nullptr;
        if (booleans.contains(name)) return column.getInt() != 0;
        if (name == "failures") return Json::parse(column.getString());
        if (column.isInteger()) return static_cast<std::int64_t>(column.getInt64());
        if (column.isFloat()) return column.getDouble();
        return column.getString();
    }

    Json rowToJson(SQLite::Statement& statement)
    {
        Json row = Json::object();
        for (int i = 0; i < statement.getColumnCount(); ++i)
        {
            const std::string name = statement.getColumnName(i);
            row[name] = columnToJson(statement.getColumn(i), name);
        }
        return row;
    }

    Json rowsToJson(SQLite::Statement& statement)
    {
        Json rows = Json::array();
        while (statement.executeStep()) rows.push_back(rowToJson(statement));
        return rows;
    }

    std::string filtered(const std::string& columns, const std::string& select, const sql::Filter& filter)
    {
        return "SELECT " + columns + " FROM (" + select + ") WHERE " + filter.where();
    }
}

namespace sql
{
    void Filter::add(const std::string& condition)
    {
        where_ += " AND " + condition;
    }

    void Filter::add(const std::string& condition, Value value)
    {
        add(condition);
        values_.push_back(std::move(value));
    }

    void Filter::add(const std::string& condition, Value first, Value second)
    {
        add(condition);
        values_.push_back(std::move(first));
        values_.push_back(std::move(second));
    }

    int execute(SQLite::Database& db, const std::string& statement, const std::vector<Value>& values)
    {
        SQLite::Statement query(db, statement);
        bindAll(query, values);
        return query.exec();
    }

    std::int64_t insert(SQLite::Database& db, const std::string& statement, const std::vector<Value>& values)
    {
        execute(db, statement, values);
        return db.getLastInsertRowid();
    }

    std::optional<Json> findOne(SQLite::Database& db, const std::string& select, const Filter& filter)
    {
        SQLite::Statement query(db, filtered("*", select, filter) + " LIMIT 1");
        bindAll(query, filter.values());
        if (!query.executeStep()) return std::nullopt;
        return rowToJson(query);
    }

    Json getById(SQLite::Database& db, const std::string& select, const std::string& resource, std::int64_t id)
    {
        Filter filter;
        filter.add("id = ?", id);
        auto row = findOne(db, select, filter);
        if (!row) throw ApiError::notFound(resource, id);
        return std::move(*row);
    }

    Json listAll(SQLite::Database& db, const std::string& select, const Filter& filter, const std::string& orderBy)
    {
        SQLite::Statement query(db, filtered("*", select, filter) + " ORDER BY " + orderBy);
        bindAll(query, filter.values());
        return rowsToJson(query);
    }

    Json listPage(SQLite::Database& db, const std::string& select, const Filter& filter,
                  const std::string& orderBy, const Page& page)
    {
        SQLite::Statement count(db, filtered("COUNT(*)", select, filter));
        bindAll(count, filter.values());
        count.executeStep();
        const std::int64_t total = count.getColumn(0).getInt64();

        SQLite::Statement query(db, filtered("*", select, filter) + " ORDER BY " + orderBy + " LIMIT ? OFFSET ?");
        auto values = filter.values();
        values.emplace_back(page.limit);
        values.emplace_back(page.offset);
        bindAll(query, values);

        Json result;
        result["data"] = rowsToJson(query);
        result["pagination"] = {{"limit", page.limit}, {"offset", page.offset}, {"total", total}};
        return result;
    }
}
