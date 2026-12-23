#pragma once

#include <mutex>
#include <string>
#include <type_traits>
#include <utility>

#include <SQLiteCpp/SQLiteCpp.h>

// Owns the SQLite connection. Crow serves requests from several threads, so all
// access goes through read() and write(), which take turns on the connection.
// They must not be nested.
class Database
{
public:
    // Creates the file, its folder and the tables when they do not exist.
    explicit Database(const std::string& path);

    template <typename Work>
    auto read(Work&& work)
    {
        const std::scoped_lock lock(mutex_);
        return std::forward<Work>(work)(connection_);
    }

    // Runs the work in a transaction that is rolled back if it throws.
    template <typename Work>
    auto write(Work&& work)
    {
        const std::scoped_lock lock(mutex_);
        SQLite::Transaction transaction(connection_);
        if constexpr (std::is_void_v<std::invoke_result_t<Work, SQLite::Database&>>)
        {
            std::forward<Work>(work)(connection_);
            transaction.commit();
        }
        else
        {
            auto result = std::forward<Work>(work)(connection_);
            transaction.commit();
            return result;
        }
    }

private:
    std::mutex mutex_;
    SQLite::Database connection_;
};
