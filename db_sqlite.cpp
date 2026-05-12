#include "db_sqlite.h"
#include <iostream>
#include <algorithm>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <wincrypt.h>
#endif

// ─── Password Hashing (SHA-256) ───
std::string Database::hashPassword(const std::string& password) {
#ifdef _WIN32
    static const char hex[] = "0123456789abcdef";
    HCRYPTPROV hProv = 0;
    HCRYPTHASH hHash = 0;
    BYTE hash[32];
    DWORD hashLen = 32;
    std::string result;

    if (!CryptAcquireContextA(&hProv, nullptr, MS_ENH_RSA_AES_PROV_A, PROV_RSA_AES, CRYPT_VERIFYCONTEXT))
        return "";

    if (CryptCreateHash(hProv, CALG_SHA_256, 0, 0, &hHash)) {
        CryptHashData(hHash, (const BYTE*)password.data(), (DWORD)password.size(), 0);
        CryptGetHashParam(hHash, HP_HASHVAL, hash, &hashLen, 0);
        CryptDestroyHash(hHash);

        result.resize(64);
        for (int i = 0; i < 32; i++) {
            result[i * 2] = hex[hash[i] >> 4];
            result[i * 2 + 1] = hex[hash[i] & 0xf];
        }
    }

    CryptReleaseContext(hProv, 0);
    return result;
#else
    // Non-Windows: need -lcrypto (OpenSSL)
    // For simplicity, use a fixed stub — replace with real SHA-256 if porting
    (void)password;
    return "";
#endif
}

Database::Database() : db(nullptr), currentUserId(0), currentBookId(0), currentBookName("") {}
Database::~Database() { if (db) sqlite3_close(db); }

bool Database::execSQL(const std::string& sql) {
    std::lock_guard<std::recursive_mutex> lock(mtx);
    char* err = nullptr;
    int rc = sqlite3_exec(db, sql.c_str(), nullptr, nullptr, &err);
    if (rc != SQLITE_OK) {
        std::cerr << "SQL Error (rc=" << rc << "): " << (err ? err : "unknown")
                  << "\n  SQL: " << sql.substr(0, 200) << std::endl;
        sqlite3_free(err);
        return false;
    }
    return true;
}

bool Database::open(const std::string& dbPath) {
    std::lock_guard<std::recursive_mutex> lock(mtx);
    if (sqlite3_open(dbPath.c_str(), &db) != SQLITE_OK) {
        std::cerr << "Failed to open database: " << sqlite3_errmsg(db) << std::endl;
        return false;
    }
    execSQL("PRAGMA foreign_keys = ON");
    execSQL("PRAGMA journal_mode = WAL");
    return true;
}

bool Database::isColumnExists(const std::string& table, const std::string& column) {
    std::lock_guard<std::recursive_mutex> lock(mtx);
    std::string sql = "PRAGMA table_info(" + table + ")";
    sqlite3_stmt* stmt;
    if (sqlite3_prepare_v2(db, sql.c_str(), -1, &stmt, nullptr) != SQLITE_OK)
        return false;
    bool found = false;
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        if (column == reinterpret_cast<const char*>(sqlite3_column_text(stmt, 1))) {
            found = true;
            break;
        }
    }
    sqlite3_finalize(stmt);
    return found;
}

void Database::initTables() {
    std::lock_guard<std::recursive_mutex> lock(mtx);
    execSQL("CREATE TABLE IF NOT EXISTS user ("
        "user_id INTEGER PRIMARY KEY AUTOINCREMENT,"
        "username TEXT UNIQUE NOT NULL,"
        "password TEXT NOT NULL,"
        "create_time TEXT NOT NULL"
        ")");

    execSQL("CREATE TABLE IF NOT EXISTS category ("
        "category_id INTEGER PRIMARY KEY AUTOINCREMENT,"
        "category_name TEXT NOT NULL,"
        "type INTEGER NOT NULL,"
        "user_id INTEGER NOT NULL DEFAULT 1,"
        "create_time TEXT NOT NULL,"
        "UNIQUE(user_id, type, category_name)"
        ")");

    execSQL("CREATE TABLE IF NOT EXISTS account_book ("
        "book_id INTEGER PRIMARY KEY AUTOINCREMENT,"
        "book_name TEXT NOT NULL,"
        "user_id INTEGER NOT NULL DEFAULT 1,"
        "is_default INTEGER DEFAULT 0"
        ")");

    execSQL("CREATE TABLE IF NOT EXISTS record ("
        "record_id INTEGER PRIMARY KEY AUTOINCREMENT,"
        "user_id INTEGER NOT NULL DEFAULT 1,"
        "book_id INTEGER NOT NULL DEFAULT 1,"
        "category_id INTEGER NOT NULL,"
        "type INTEGER NOT NULL,"
        "amount REAL NOT NULL,"
        "record_time TEXT NOT NULL,"
        "remark TEXT DEFAULT '',"
        "pay_way TEXT DEFAULT '',"
        "create_time TEXT NOT NULL,"
        "update_time TEXT"
        ")");

    execSQL("CREATE TABLE IF NOT EXISTS budget ("
        "budget_id INTEGER PRIMARY KEY AUTOINCREMENT,"
        "user_id INTEGER NOT NULL DEFAULT 1,"
        "book_id INTEGER NOT NULL DEFAULT 1,"
        "budget_month TEXT NOT NULL,"
        "category_id INTEGER NOT NULL DEFAULT 0,"
        "budget_money REAL NOT NULL,"
        "create_time TEXT NOT NULL,"
        "UNIQUE(user_id, book_id, budget_month, category_id)"
        ")");

    execSQL("CREATE TABLE IF NOT EXISTS year_budget ("
        "budget_id INTEGER PRIMARY KEY AUTOINCREMENT,"
        "user_id INTEGER NOT NULL DEFAULT 1,"
        "book_id INTEGER NOT NULL DEFAULT 1,"
        "year INTEGER NOT NULL,"
        "category_id INTEGER NOT NULL,"
        "budget_money REAL NOT NULL,"
        "create_time TEXT NOT NULL,"
        "UNIQUE(user_id, book_id, year, category_id)"
        ")");

    // ── Indexes for performance ──
    execSQL("CREATE INDEX IF NOT EXISTS idx_record_time ON record(record_time)");
    execSQL("CREATE INDEX IF NOT EXISTS idx_record_user_book_time ON record(user_id, book_id, record_time)");

    // Default data (categories, default book, default user) are created
    // on-demand via registerUser() — no pre-seeded data here.
}

// ============= Auth =============

long long Database::getCurrentUserId() {
    std::lock_guard<std::recursive_mutex> lock(mtx);
    return currentUserId;
}

long long Database::getCurrentBookId() {
    std::lock_guard<std::recursive_mutex> lock(mtx);
    return currentBookId;
}

std::string Database::getCurrentBookName() {
    std::lock_guard<std::recursive_mutex> lock(mtx);
    return currentBookName;
}

bool Database::authenticateUser(const std::string& username, const std::string& password) {
    std::lock_guard<std::recursive_mutex> lock(mtx);
    std::string sql = "SELECT user_id, password FROM user WHERE username='" + escape(username) + "'";
    sqlite3_stmt* stmt;
    if (sqlite3_prepare_v2(db, sql.c_str(), -1, &stmt, nullptr) != SQLITE_OK) return false;

    bool ok = false;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        long long userId = sqlite3_column_int64(stmt, 0);
        const char* stored = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 1));
        if (stored) {
            std::string storedStr(stored);
            bool match = false;
            // SHA-256 hex hash is 64 chars; if stored is 64 hex chars, compare as hash
            if (storedStr.length() == 64 && storedStr.find_first_not_of("0123456789abcdef") == std::string::npos) {
                match = (hashPassword(password) == storedStr);
            } else {
                // Legacy: stored is plain-text password
                match = (password == storedStr);
                // Upgrade to hash
                if (match) {
                    std::string newHash = hashPassword(password);
                    execSQL("UPDATE user SET password='" + newHash + "' WHERE user_id=" + std::to_string(userId));
                }
            }
            if (match) {
                currentUserId = userId;
                ok = true;
            }
        }
    }
    sqlite3_finalize(stmt);

    if (ok) setCurrentUser(currentUserId);
    return ok;
}

long long Database::registerUser(const std::string& username, const std::string& password) {
    std::lock_guard<std::recursive_mutex> lock(mtx);
    std::string pwHash = hashPassword(password);
    if (pwHash.empty()) return -1;

    std::string sql = "INSERT INTO user(username,password,create_time) VALUES('"
        + escape(username) + "','" + pwHash + "','" + getCurrentTimeStr() + "')";
    if (!execSQL(sql)) return -1;
    long long userId = sqlite3_last_insert_rowid(db);

    // Create default account book for new user
    std::string bookSql = "INSERT INTO account_book(book_name,user_id,is_default) VALUES('默认账本',"
        + std::to_string(userId) + ",1)";
    execSQL(bookSql);

    // Copy default categories for new user
    std::string now = getCurrentTimeStr();
    const char* incomeCats[] = {"工资", "奖金", "兼职", "投资收益", "红包", "其他收入"};
    const char* expenseCats[] = {"餐饮", "交通", "购物", "住房", "水电", "通讯",
                                  "娱乐", "医疗", "教育", "人情", "服饰", "其他支出"};
    for (const char* name : incomeCats) {
        execSQL("INSERT INTO category(category_name,type,user_id,create_time) VALUES('"
            + std::string(name) + "',1," + std::to_string(userId) + ",'" + now + "')");
    }
    for (const char* name : expenseCats) {
        execSQL("INSERT INTO category(category_name,type,user_id,create_time) VALUES('"
            + std::string(name) + "',2," + std::to_string(userId) + ",'" + now + "')");
    }

    currentUserId = userId;
    setCurrentUser(userId);
    return userId;
}

bool Database::setCurrentUser(long long userId) {
    std::lock_guard<std::recursive_mutex> lock(mtx);
    currentUserId = userId;

    // Load default book for this user
    std::string sql = "SELECT book_id, book_name FROM account_book WHERE user_id="
        + std::to_string(userId) + " AND is_default=1 LIMIT 1";
    sqlite3_stmt* stmt;
    if (sqlite3_prepare_v2(db, sql.c_str(), -1, &stmt, nullptr) == SQLITE_OK) {
        if (sqlite3_step(stmt) == SQLITE_ROW) {
            currentBookId = sqlite3_column_int64(stmt, 0);
            const char* name = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 1));
            currentBookName = name ? name : "默认账本";
        }
        sqlite3_finalize(stmt);
        return true;
    }
    return false;
}

// ============= Categories =============

std::vector<Category> Database::getCategories(int type) {
    std::lock_guard<std::recursive_mutex> lock(mtx);
    std::vector<Category> result;
    std::string sql = "SELECT category_id, category_name, type FROM category WHERE user_id="
        + std::to_string(currentUserId);
    if (type > 0) sql += " AND type=" + std::to_string(type);
    sql += " ORDER BY category_id";

    sqlite3_stmt* stmt;
    if (sqlite3_prepare_v2(db, sql.c_str(), -1, &stmt, nullptr) != SQLITE_OK) return result;
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        result.push_back({
            sqlite3_column_int64(stmt, 0),
            reinterpret_cast<const char*>(sqlite3_column_text(stmt, 1)),
            sqlite3_column_int(stmt, 2)
        });
    }
    sqlite3_finalize(stmt);
    return result;
}

long long Database::addCategory(const std::string& name, int type) {
    std::lock_guard<std::recursive_mutex> lock(mtx);
    std::string sql = "INSERT INTO category(category_name,type,user_id,create_time) VALUES('"
        + escape(name) + "'," + std::to_string(type) + "," + std::to_string(currentUserId)
        + ",'" + getCurrentTimeStr() + "')";
    if (!execSQL(sql)) return -1;
    return sqlite3_last_insert_rowid(db);
}

bool Database::deleteCategory(long long categoryId) {
    std::lock_guard<std::recursive_mutex> lock(mtx);
    std::string sql = "DELETE FROM category WHERE category_id=" + std::to_string(categoryId)
        + " AND user_id=" + std::to_string(currentUserId);
    return execSQL(sql);
}

bool Database::updateCategory(long long categoryId, const std::string& newName) {
    std::lock_guard<std::recursive_mutex> lock(mtx);
    std::string sql = "UPDATE category SET category_name='" + escape(newName)
        + "' WHERE category_id=" + std::to_string(categoryId)
        + " AND user_id=" + std::to_string(currentUserId);
    return execSQL(sql);
}

// ============= Records =============

long long Database::addRecord(int type, long long categoryId, double amount,
                              const std::string& recordTime, const std::string& remark,
                              const std::string& payWay) {
    std::lock_guard<std::recursive_mutex> lock(mtx);
    std::string now = getCurrentTimeStr();
    std::string sql = "INSERT INTO record(user_id,book_id,category_id,type,amount,record_time,remark,pay_way,create_time) VALUES("
        + std::to_string(currentUserId) + "," + std::to_string(currentBookId) + "," + std::to_string(categoryId)
        + "," + std::to_string(type) + "," + fmt(amount)
        + ",'" + escape(recordTime) + "','" + escape(remark) + "','" + escape(payWay) + "','" + now + "')";
    if (!execSQL(sql)) return -1;
    return sqlite3_last_insert_rowid(db);
}

bool Database::deleteRecord(long long recordId) {
    std::lock_guard<std::recursive_mutex> lock(mtx);
    return execSQL("DELETE FROM record WHERE record_id=" + std::to_string(recordId)
        + " AND user_id=" + std::to_string(currentUserId)
        + " AND book_id=" + std::to_string(currentBookId));
}

std::vector<Record> Database::queryRecords(const std::string& month, int type,
                                            long long categoryId, int page, int pageSize) {
    std::lock_guard<std::recursive_mutex> lock(mtx);
    std::vector<Record> result;
    std::string sql = "SELECT r.record_id, r.type, r.category_id, "
        "COALESCE(c.category_name,''), r.amount, r.record_time, r.remark, r.pay_way, r.create_time "
        "FROM record r LEFT JOIN category c ON r.category_id=c.category_id "
        "WHERE r.user_id=" + std::to_string(currentUserId)
        + " AND r.book_id=" + std::to_string(currentBookId);

    if (!month.empty()) {
        sql += " AND r.record_time LIKE '" + month + "%'";
    }
    if (type > 0) {
        sql += " AND r.type=" + std::to_string(type);
    }
    if (categoryId > 0) {
        sql += " AND r.category_id=" + std::to_string(categoryId);
    }
    sql += " ORDER BY r.record_time DESC, r.record_id DESC LIMIT "
        + std::to_string(pageSize) + " OFFSET " + std::to_string((page - 1) * pageSize);

    sqlite3_stmt* stmt;
    if (sqlite3_prepare_v2(db, sql.c_str(), -1, &stmt, nullptr) != SQLITE_OK) return result;
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        Record r;
        r.recordId = sqlite3_column_int64(stmt, 0);
        r.type = sqlite3_column_int(stmt, 1);
        r.categoryId = sqlite3_column_int64(stmt, 2);
        r.categoryName = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 3));
        r.amount = sqlite3_column_double(stmt, 4);
        r.recordTime = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 5));
        const char* rem = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 6));
        r.remark = rem ? rem : "";
        const char* pw = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 7));
        r.payWay = pw ? pw : "";
        r.createTime = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 8));
        result.push_back(r);
    }
    sqlite3_finalize(stmt);
    return result;
}

int Database::getRecordCount(const std::string& month, int type, long long categoryId) {
    std::lock_guard<std::recursive_mutex> lock(mtx);
    std::string sql = "SELECT COUNT(*) FROM record WHERE user_id="
        + std::to_string(currentUserId) + " AND book_id=" + std::to_string(currentBookId);
    if (!month.empty()) sql += " AND record_time LIKE '" + month + "%'";
    if (type > 0) sql += " AND type=" + std::to_string(type);
    if (categoryId > 0) sql += " AND category_id=" + std::to_string(categoryId);

    sqlite3_stmt* stmt;
    if (sqlite3_prepare_v2(db, sql.c_str(), -1, &stmt, nullptr) != SQLITE_OK) return 0;
    int count = 0;
    if (sqlite3_step(stmt) == SQLITE_ROW) count = sqlite3_column_int(stmt, 0);
    sqlite3_finalize(stmt);
    return count;
}

Record Database::getRecord(long long recordId) {
    std::lock_guard<std::recursive_mutex> lock(mtx);
    Record r = {};
    std::string sql = "SELECT r.record_id, r.type, r.category_id, "
        "COALESCE(c.category_name,''), r.amount, r.record_time, r.remark, r.pay_way, r.create_time "
        "FROM record r LEFT JOIN category c ON r.category_id=c.category_id "
        "WHERE r.record_id=" + std::to_string(recordId)
        + " AND r.user_id=" + std::to_string(currentUserId)
        + " AND r.book_id=" + std::to_string(currentBookId);

    sqlite3_stmt* stmt;
    if (sqlite3_prepare_v2(db, sql.c_str(), -1, &stmt, nullptr) != SQLITE_OK) return r;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        r.recordId = sqlite3_column_int64(stmt, 0);
        r.type = sqlite3_column_int(stmt, 1);
        r.categoryId = sqlite3_column_int64(stmt, 2);
        r.categoryName = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 3));
        r.amount = sqlite3_column_double(stmt, 4);
        r.recordTime = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 5));
        const char* rem = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 6));
        r.remark = rem ? rem : "";
        const char* pw = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 7));
        r.payWay = pw ? pw : "";
        r.createTime = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 8));
    }
    sqlite3_finalize(stmt);
    return r;
}

// ============= Dashboard =============

double Database::getTotalIncome(const std::string& month) {
    std::lock_guard<std::recursive_mutex> lock(mtx);
    std::string sql = "SELECT COALESCE(SUM(amount),0) FROM record WHERE user_id="
        + std::to_string(currentUserId) + " AND book_id=" + std::to_string(currentBookId) + " AND type=1";
    if (!month.empty()) sql += " AND record_time LIKE '" + month + "%'";

    sqlite3_stmt* stmt;
    if (sqlite3_prepare_v2(db, sql.c_str(), -1, &stmt, nullptr) != SQLITE_OK) return 0;
    double total = 0;
    if (sqlite3_step(stmt) == SQLITE_ROW) total = sqlite3_column_double(stmt, 0);
    sqlite3_finalize(stmt);
    return total;
}

double Database::getTotalExpense(const std::string& month) {
    std::lock_guard<std::recursive_mutex> lock(mtx);
    std::string sql = "SELECT COALESCE(SUM(amount),0) FROM record WHERE user_id="
        + std::to_string(currentUserId) + " AND book_id=" + std::to_string(currentBookId) + " AND type=2";
    if (!month.empty()) sql += " AND record_time LIKE '" + month + "%'";

    sqlite3_stmt* stmt;
    if (sqlite3_prepare_v2(db, sql.c_str(), -1, &stmt, nullptr) != SQLITE_OK) return 0;
    double total = 0;
    if (sqlite3_step(stmt) == SQLITE_ROW) total = sqlite3_column_double(stmt, 0);
    sqlite3_finalize(stmt);
    return total;
}

std::vector<Record> Database::getRecentRecords(int limit) {
    return queryRecords("", 0, -1, 1, limit);
}

std::vector<std::pair<std::string, double>> Database::getCategoryBreakdown(const std::string& month, int type) {
    std::lock_guard<std::recursive_mutex> lock(mtx);
    std::vector<std::pair<std::string, double>> result;
    std::string sql = "SELECT COALESCE(c.category_name,'未分类'), SUM(r.amount) "
        "FROM record r LEFT JOIN category c ON r.category_id=c.category_id "
        "WHERE r.user_id=" + std::to_string(currentUserId)
        + " AND r.book_id=" + std::to_string(currentBookId) + " AND r.type=" + std::to_string(type);
    if (!month.empty()) sql += " AND r.record_time LIKE '" + month + "%'";
    sql += " GROUP BY r.category_id ORDER BY SUM(r.amount) DESC";

    sqlite3_stmt* stmt;
    if (sqlite3_prepare_v2(db, sql.c_str(), -1, &stmt, nullptr) != SQLITE_OK) return result;
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        result.push_back({
            reinterpret_cast<const char*>(sqlite3_column_text(stmt, 0)),
            sqlite3_column_double(stmt, 1)
        });
    }
    sqlite3_finalize(stmt);
    return result;
}

// ============= Statistics =============

MonthStats Database::getMonthStats(const std::string& month) {
    std::lock_guard<std::recursive_mutex> lock(mtx);
    MonthStats stats = {};
    stats.totalIncome = getTotalIncome(month);
    stats.totalExpense = getTotalExpense(month);
    stats.balance = stats.totalIncome - stats.totalExpense;
    stats.incomeByCategory = getCategoryBreakdown(month, 1);
    stats.expenseByCategory = getCategoryBreakdown(month, 2);

    // Daily expense breakdown
    std::string sql = "SELECT substr(record_time,1,10), SUM(amount) FROM record "
        "WHERE user_id=" + std::to_string(currentUserId)
        + " AND book_id=" + std::to_string(currentBookId)
        + " AND type=2 AND record_time LIKE '" + month + "%' "
        "GROUP BY substr(record_time,1,10) ORDER BY substr(record_time,1,10)";

    sqlite3_stmt* stmt;
    if (sqlite3_prepare_v2(db, sql.c_str(), -1, &stmt, nullptr) == SQLITE_OK) {
        while (sqlite3_step(stmt) == SQLITE_ROW) {
            stats.dailyExpense.push_back({
                reinterpret_cast<const char*>(sqlite3_column_text(stmt, 0)),
                sqlite3_column_double(stmt, 1)
            });
        }
        sqlite3_finalize(stmt);
    }
    return stats;
}

std::vector<std::pair<std::string, double>> Database::getYearlyStats(int year) {
    std::lock_guard<std::recursive_mutex> lock(mtx);
    std::vector<std::pair<std::string, double>> result;
    std::string yearStr = std::to_string(year);
    std::string sql = "SELECT substr(record_time,1,7), SUM(amount) FROM record "
        "WHERE user_id=" + std::to_string(currentUserId)
        + " AND book_id=" + std::to_string(currentBookId) + " AND type=2 "
        "AND record_time LIKE '" + yearStr + "%' "
        "GROUP BY substr(record_time,1,7) ORDER BY substr(record_time,1,7)";

    sqlite3_stmt* stmt;
    if (sqlite3_prepare_v2(db, sql.c_str(), -1, &stmt, nullptr) == SQLITE_OK) {
        while (sqlite3_step(stmt) == SQLITE_ROW) {
            result.push_back({
                reinterpret_cast<const char*>(sqlite3_column_text(stmt, 0)),
                sqlite3_column_double(stmt, 1)
            });
        }
        sqlite3_finalize(stmt);
    }
    return result;
}

// ============= Budget =============

bool Database::setMonthBudget(const std::string& month, long long categoryId, double amount) {
    std::lock_guard<std::recursive_mutex> lock(mtx);
    std::string sql = "INSERT OR REPLACE INTO budget(user_id,book_id,budget_month,category_id,budget_money,create_time) VALUES("
        + std::to_string(currentUserId) + "," + std::to_string(currentBookId) + ",'" + escape(month) + "',"
        + std::to_string(categoryId) + "," + fmt(amount)
        + ",'" + getCurrentTimeStr() + "')";
    return execSQL(sql);
}

std::vector<Budget> Database::getMonthBudgets(const std::string& month) {
    std::lock_guard<std::recursive_mutex> lock(mtx);
    std::vector<Budget> result;
    std::string sql = "SELECT b.budget_id, b.budget_month, b.category_id, "
        "COALESCE(c.category_name,'全部'), b.budget_money "
        "FROM budget b LEFT JOIN category c ON b.category_id=c.category_id "
        "WHERE b.user_id=" + std::to_string(currentUserId)
        + " AND b.book_id=" + std::to_string(currentBookId)
        + " AND b.budget_month='" + month + "' ORDER BY b.category_id";

    sqlite3_stmt* stmt;
    if (sqlite3_prepare_v2(db, sql.c_str(), -1, &stmt, nullptr) != SQLITE_OK) return result;
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        result.push_back({
            sqlite3_column_int64(stmt, 0),
            reinterpret_cast<const char*>(sqlite3_column_text(stmt, 1)),
            sqlite3_column_int64(stmt, 2),
            reinterpret_cast<const char*>(sqlite3_column_text(stmt, 3)),
            sqlite3_column_double(stmt, 4)
        });
    }
    sqlite3_finalize(stmt);
    return result;
}

double Database::getMonthBudget(const std::string& month, long long categoryId) {
    std::lock_guard<std::recursive_mutex> lock(mtx);
    std::string sql = "SELECT COALESCE(SUM(budget_money),0) FROM budget WHERE user_id="
        + std::to_string(currentUserId) + " AND book_id=" + std::to_string(currentBookId)
        + " AND budget_month='" + month + "'";
    if (categoryId >= 0) sql += " AND category_id=" + std::to_string(categoryId);

    sqlite3_stmt* stmt;
    if (sqlite3_prepare_v2(db, sql.c_str(), -1, &stmt, nullptr) != SQLITE_OK) return 0;
    double total = 0;
    if (sqlite3_step(stmt) == SQLITE_ROW) total = sqlite3_column_double(stmt, 0);
    sqlite3_finalize(stmt);
    return total;
}

bool Database::deleteMonthBudget(const std::string& month, long long categoryId) {
    std::lock_guard<std::recursive_mutex> lock(mtx);
    std::string sql = "DELETE FROM budget WHERE user_id=" + std::to_string(currentUserId)
        + " AND book_id=" + std::to_string(currentBookId)
        + " AND budget_month='" + month + "' AND category_id=" + std::to_string(categoryId);
    return execSQL(sql);
}

bool Database::deleteYearBudget(int year, long long categoryId) {
    std::lock_guard<std::recursive_mutex> lock(mtx);
    std::string sql = "DELETE FROM year_budget WHERE user_id=" + std::to_string(currentUserId)
        + " AND book_id=" + std::to_string(currentBookId)
        + " AND year=" + std::to_string(year) + " AND category_id=" + std::to_string(categoryId);
    return execSQL(sql);
}

bool Database::setYearBudget(int year, long long categoryId, double amount) {
    std::lock_guard<std::recursive_mutex> lock(mtx);
    std::string sql = "INSERT OR REPLACE INTO year_budget(user_id,book_id,year,category_id,budget_money,create_time) VALUES("
        + std::to_string(currentUserId) + "," + std::to_string(currentBookId) + "," + std::to_string(year) + ","
        + std::to_string(categoryId) + "," + fmt(amount)
        + ",'" + getCurrentTimeStr() + "')";
    return execSQL(sql);
}

double Database::getYearBudget(int year, long long categoryId) {
    std::lock_guard<std::recursive_mutex> lock(mtx);
    std::string sql = "SELECT COALESCE(SUM(budget_money),0) FROM year_budget WHERE user_id="
        + std::to_string(currentUserId) + " AND book_id=" + std::to_string(currentBookId)
        + " AND year=" + std::to_string(year);
    if (categoryId >= 0) sql += " AND category_id=" + std::to_string(categoryId);

    sqlite3_stmt* stmt;
    if (sqlite3_prepare_v2(db, sql.c_str(), -1, &stmt, nullptr) != SQLITE_OK) return 0;
    double total = 0;
    if (sqlite3_step(stmt) == SQLITE_ROW) total = sqlite3_column_double(stmt, 0);
    sqlite3_finalize(stmt);
    return total;
}

std::vector<YearBudget> Database::getYearBudgets(int year) {
    std::lock_guard<std::recursive_mutex> lock(mtx);
    std::vector<YearBudget> result;
    std::string sql = "SELECT b.budget_id, b.year, b.category_id, "
        "COALESCE(c.category_name,'全部'), b.budget_money "
        "FROM year_budget b LEFT JOIN category c ON b.category_id=c.category_id "
        "WHERE b.user_id=" + std::to_string(currentUserId)
        + " AND b.book_id=" + std::to_string(currentBookId)
        + " AND b.year=" + std::to_string(year) + " ORDER BY b.category_id";

    sqlite3_stmt* stmt;
    if (sqlite3_prepare_v2(db, sql.c_str(), -1, &stmt, nullptr) != SQLITE_OK) return result;
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        result.push_back({
            sqlite3_column_int64(stmt, 0),
            sqlite3_column_int(stmt, 1),
            sqlite3_column_int64(stmt, 2),
            reinterpret_cast<const char*>(sqlite3_column_text(stmt, 3)),
            sqlite3_column_double(stmt, 4)
        });
    }
    sqlite3_finalize(stmt);
    return result;
}

std::unordered_map<long long, double> Database::getCategoryExpensesBatch(const std::string& month) {
    std::lock_guard<std::recursive_mutex> lock(mtx);
    std::unordered_map<long long, double> result;
    std::string sql = "SELECT category_id, SUM(amount) FROM record WHERE user_id="
        + std::to_string(currentUserId) + " AND book_id=" + std::to_string(currentBookId)
        + " AND type=2 AND record_time LIKE '" + escape(month) + "%' "
        "GROUP BY category_id";
    sqlite3_stmt* stmt;
    if (sqlite3_prepare_v2(db, sql.c_str(), -1, &stmt, nullptr) == SQLITE_OK) {
        while (sqlite3_step(stmt) == SQLITE_ROW) {
            result[sqlite3_column_int64(stmt, 0)] = sqlite3_column_double(stmt, 1);
        }
        sqlite3_finalize(stmt);
    }
    return result;
}

double Database::getCategoryExpense(const std::string& month, long long categoryId) {
    std::lock_guard<std::recursive_mutex> lock(mtx);
    std::string sql = "SELECT COALESCE(SUM(amount),0) FROM record WHERE user_id="
        + std::to_string(currentUserId) + " AND book_id=" + std::to_string(currentBookId)
        + " AND type=2 AND category_id=" + std::to_string(categoryId);
    if (!month.empty()) sql += " AND record_time LIKE '" + month + "%'";

    sqlite3_stmt* stmt;
    if (sqlite3_prepare_v2(db, sql.c_str(), -1, &stmt, nullptr) != SQLITE_OK) return 0;
    double total = 0;
    if (sqlite3_step(stmt) == SQLITE_ROW) total = sqlite3_column_double(stmt, 0);
    sqlite3_finalize(stmt);
    return total;
}

// ============= Account Book =============

std::vector<AccountBookInfo> Database::getBooks() {
    std::lock_guard<std::recursive_mutex> lock(mtx);
    std::vector<AccountBookInfo> result;
    std::string sql = "SELECT book_id, book_name, is_default FROM account_book WHERE user_id="
        + std::to_string(currentUserId) + " ORDER BY is_default DESC, book_id ASC";
    sqlite3_stmt* stmt;
    if (sqlite3_prepare_v2(db, sql.c_str(), -1, &stmt, nullptr) != SQLITE_OK) return result;
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        result.push_back({
            sqlite3_column_int64(stmt, 0),
            reinterpret_cast<const char*>(sqlite3_column_text(stmt, 1)),
            sqlite3_column_int(stmt, 2) != 0
        });
    }
    sqlite3_finalize(stmt);
    return result;
}

long long Database::createBook(const std::string& name) {
    std::lock_guard<std::recursive_mutex> lock(mtx);
    std::string sql = "INSERT INTO account_book(book_name,user_id) VALUES('"
        + escape(name) + "'," + std::to_string(currentUserId) + ")";
    if (!execSQL(sql)) return -1;
    return sqlite3_last_insert_rowid(db);
}

bool Database::renameBook(long long bookId, const std::string& newName) {
    std::lock_guard<std::recursive_mutex> lock(mtx);
    std::string sql = "UPDATE account_book SET book_name='" + escape(newName)
        + "' WHERE book_id=" + std::to_string(bookId)
        + " AND user_id=" + std::to_string(currentUserId);
    if (execSQL(sql)) {
        if (bookId == currentBookId) currentBookName = newName;
        return true;
    }
    return false;
}

bool Database::deleteBook(long long bookId) {
    std::lock_guard<std::recursive_mutex> lock(mtx);
    if (bookId == currentBookId) return false;
    execSQL("DELETE FROM record WHERE book_id=" + std::to_string(bookId) + " AND user_id=" + std::to_string(currentUserId));
    execSQL("DELETE FROM budget WHERE book_id=" + std::to_string(bookId) + " AND user_id=" + std::to_string(currentUserId));
    execSQL("DELETE FROM year_budget WHERE book_id=" + std::to_string(bookId) + " AND user_id=" + std::to_string(currentUserId));
    return execSQL("DELETE FROM account_book WHERE book_id=" + std::to_string(bookId) + " AND user_id=" + std::to_string(currentUserId));
}

bool Database::setCurrentBook(long long bookId) {
    std::lock_guard<std::recursive_mutex> lock(mtx);
    std::string sql = "SELECT book_id, book_name FROM account_book WHERE book_id="
        + std::to_string(bookId) + " AND user_id=" + std::to_string(currentUserId);
    sqlite3_stmt* stmt;
    if (sqlite3_prepare_v2(db, sql.c_str(), -1, &stmt, nullptr) != SQLITE_OK) return false;
    bool found = false;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        currentBookId = sqlite3_column_int64(stmt, 0);
        currentBookName = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 1));
        found = true;
    }
    sqlite3_finalize(stmt);
    return found;
}

// ============= Comparison / Top Expenses =============

std::vector<std::pair<std::string, double>> Database::getTopExpenses(const std::string& month, int limit) {
    std::lock_guard<std::recursive_mutex> lock(mtx);
    std::vector<std::pair<std::string, double>> result;
    std::string sql = "SELECT COALESCE(c.category_name,'未分类'), SUM(r.amount) "
        "FROM record r LEFT JOIN category c ON r.category_id=c.category_id "
        "WHERE r.user_id=" + std::to_string(currentUserId)
        + " AND r.book_id=" + std::to_string(currentBookId)
        + " AND r.type=2 AND r.record_time LIKE '" + month + "%' "
        "GROUP BY r.category_id ORDER BY SUM(r.amount) DESC LIMIT " + std::to_string(limit);
    sqlite3_stmt* stmt;
    if (sqlite3_prepare_v2(db, sql.c_str(), -1, &stmt, nullptr) != SQLITE_OK) return result;
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        result.push_back({
            reinterpret_cast<const char*>(sqlite3_column_text(stmt, 0)),
            sqlite3_column_double(stmt, 1)
        });
    }
    sqlite3_finalize(stmt);
    return result;
}

Database::MonthCompare Database::compareMonth(const std::string& month1, const std::string& month2) {
    std::lock_guard<std::recursive_mutex> lock(mtx);
    MonthCompare mc = {};

    auto getMonthSum = [&](const std::string& m, int type) -> double {
        std::string sql = "SELECT COALESCE(SUM(amount),0) FROM record WHERE user_id="
            + std::to_string(currentUserId) + " AND book_id=" + std::to_string(currentBookId)
            + " AND type=" + std::to_string(type) + " AND record_time LIKE '" + m + "%'";
        sqlite3_stmt* stmt;
        if (sqlite3_prepare_v2(db, sql.c_str(), -1, &stmt, nullptr) != SQLITE_OK) return 0;
        double v = 0;
        if (sqlite3_step(stmt) == SQLITE_ROW) v = sqlite3_column_double(stmt, 0);
        sqlite3_finalize(stmt);
        return v;
    };

    mc.income1 = getMonthSum(month1, 1);
    mc.expense1 = getMonthSum(month1, 2);
    mc.balance1 = mc.income1 - mc.expense1;
    mc.income2 = getMonthSum(month2, 1);
    mc.expense2 = getMonthSum(month2, 2);
    mc.balance2 = mc.income2 - mc.expense2;

    // Top 5 expenses for month1
    mc.topExpenses = getTopExpenses(month1, 5);
    return mc;
}

Database::YearCompare Database::compareYear(int year1, int year2) {
    std::lock_guard<std::recursive_mutex> lock(mtx);
    YearCompare yc = {};

    auto getYearSum = [&](int year, int type) -> double {
        std::string ys = std::to_string(year) + "-01-01";
        std::string ye = std::to_string(year + 1) + "-01-01";
        std::string sql = "SELECT COALESCE(SUM(amount),0) FROM record WHERE user_id="
            + std::to_string(currentUserId) + " AND book_id=" + std::to_string(currentBookId)
            + " AND type=" + std::to_string(type)
            + " AND record_time >= '" + ys + "' AND record_time < '" + ye + "'";
        sqlite3_stmt* stmt;
        if (sqlite3_prepare_v2(db, sql.c_str(), -1, &stmt, nullptr) != SQLITE_OK) return 0;
        double v = 0;
        if (sqlite3_step(stmt) == SQLITE_ROW) v = sqlite3_column_double(stmt, 0);
        sqlite3_finalize(stmt);
        return v;
    };

    yc.income1 = getYearSum(year1, 1);
    yc.expense1 = getYearSum(year1, 2);
    yc.balance1 = yc.income1 - yc.expense1;
    yc.income2 = getYearSum(year2, 1);
    yc.expense2 = getYearSum(year2, 2);
    yc.balance2 = yc.income2 - yc.expense2;
    return yc;
}

// ============= Utils =============

std::string Database::getCurrentTimeStr() {
    time_t now = time(nullptr);
    tm* t = localtime(&now);
    char buf[20];
    strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S", t);
    return buf;
}

std::string Database::fmtMonth(int y, int m) {
    char buf[8];
    snprintf(buf, sizeof(buf), "%04d-%02d", y, m);
    return buf;
}

std::tuple<int, int, int> Database::parseDate(const std::string& dateStr) {
    int y = 0, m = 0, d = 1;
    sscanf(dateStr.c_str(), "%d-%d-%d", &y, &m, &d);
    return {y, m, d};
}

std::string Database::fmt(double v) {
    char buf[32];
    snprintf(buf, sizeof(buf), "%.2f", v);
    return buf;
}

std::string Database::escape(const std::string& v) {
    std::string out;
    out.reserve(v.size() + 4);
    for (char c : v) {
        if (c == '\'') out += "''";
        else out += c;
    }
    return out;
}
