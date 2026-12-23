#include "ReportService.h"

#include "DateTime.h"

namespace
{
    // Each query returns one row of counters for the department bound to ?.
    Json counters(SQLite::Database& db, const std::string& select, std::int64_t departmentId)
    {
        sql::Filter filter;
        filter.add("department_id = ?", departmentId);
        auto row = sql::findOne(db, select, filter).value();
        row.erase("department_id");
        return row;
    }

    const std::string kEmployees = R"sql(
        SELECT d.id AS department_id,
               COUNT(e.id) AS total,
               COALESCE(SUM(e.active), 0) AS working,
               COUNT(a.id) AS present
        FROM departments d
        LEFT JOIN employees e ON e.department_id = d.id
        LEFT JOIN attendance a ON a.employee_id = e.id AND a.check_out IS NULL
        GROUP BY d.id)sql";

    const std::string kProducts = R"sql(
        SELECT d.id AS department_id,
               COUNT(p.id) AS total,
               COALESCE(SUM(p.min_stock > COALESCE((
                   SELECT ROUND(SUM(b.quantity), 3)
                   FROM batches b
                   WHERE b.product_id = p.id
                     AND b.status = 'approved'
                     AND b.expiration_date >= date('now', 'localtime')), 0)), 0) AS low_stock
        FROM departments d
        LEFT JOIN products p ON p.department_id = d.id
        GROUP BY d.id)sql";

    // Used up batches are left out: there is nothing to do about them.
    const std::string kBatches = R"sql(
        SELECT d.id AS department_id,
               COALESCE(SUM(b.status = 'quarantine'), 0) AS quarantine,
               COALESCE(SUM(b.status = 'approved'), 0) AS approved,
               COALESCE(SUM(b.status = 'rejected'), 0) AS rejected,
               COALESCE(SUM(b.expiration_date < date('now', 'localtime')), 0) AS past_expiration,
               COALESCE(SUM(b.expiration_date BETWEEN date('now', 'localtime')
                                                  AND date('now', 'localtime', '+7 days')), 0) AS expiring_in_7_days
        FROM departments d
        LEFT JOIN products p ON p.department_id = d.id
        LEFT JOIN batches b ON b.product_id = p.id AND b.quantity > 0
        GROUP BY d.id)sql";

    const std::string kQualityChecks = R"sql(
        SELECT d.id AS department_id,
               COUNT(q.id) AS total,
               COALESCE(SUM(q.result = 'approved'), 0) AS approved,
               COALESCE(SUM(q.result = 'rejected'), 0) AS rejected,
               ROUND(100.0 * SUM(q.result = 'approved') / COUNT(q.id), 1) AS approval_rate
        FROM departments d
        LEFT JOIN products p ON p.department_id = d.id
        LEFT JOIN batches b ON b.product_id = p.id
        LEFT JOIN quality_checks q ON q.batch_id = b.id
        GROUP BY d.id)sql";
}

Json ReportService::departmentSummary(std::int64_t departmentId)
{
    return database_.read([&](SQLite::Database& db) {
        Json summary;
        summary["department"] =
            sql::getById(db, "SELECT id, name FROM departments", "department", departmentId);
        summary["employees"] = counters(db, kEmployees, departmentId);
        summary["products"] = counters(db, kProducts, departmentId);
        summary["batches"] = counters(db, kBatches, departmentId);
        summary["quality_checks"] = counters(db, kQualityChecks, departmentId);
        summary["generated_at"] = nowIso();
        return summary;
    });
}
