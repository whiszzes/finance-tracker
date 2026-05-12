#pragma once
#include <string>
#include <vector>
#include <tuple>
#include <sqlite3.h>
#include <ctime>
#include <sstream>
#include <iomanip>
#include <functional>
#include <mutex>
#include <unordered_map>

struct Record {
    long long recordId;
    int type;            // 1收入 2支出
    long long categoryId;
    std::string categoryName;
    double amount;
    std::string recordTime;
    std::string remark;
    std::string payWay;
    std::string createTime;
};

struct Category {
    long long categoryId;
    std::string categoryName;
    int type;  // 1收入 2支出
};

struct Budget {
    long long budgetId;
    std::string month;
    long long categoryId;
    std::string categoryName;
    double budgetMoney;
};

struct YearBudget {
    long long budgetId;
    int year;
    long long categoryId;
    std::string categoryName;
    double budgetMoney;
};

struct AccountBookInfo {
    long long bookId;
    std::string bookName;
    bool isDefault;
};

struct MonthStats {
    double totalIncome;
    double totalExpense;
    double balance;
    std::vector<std::pair<std::string, double>> incomeByCategory;
    std::vector<std::pair<std::string, double>> expenseByCategory;
    std::vector<std::pair<std::string, double>> dailyExpense;
};

class Database {
private:
    sqlite3* db;
    std::recursive_mutex mtx;
    long long currentUserId;
    long long currentBookId;
    std::string currentBookName;
    bool isColumnExists(const std::string& table, const std::string& column);

    // Non-copyable, non-movable
    Database(const Database&) = delete;
    Database& operator=(const Database&) = delete;
    Database(Database&&) = delete;
    Database& operator=(Database&&) = delete;

public:
    Database();
    ~Database();
    bool open(const std::string& dbPath);
    void initTables();
    long long getCurrentUserId();
    long long getCurrentBookId();
    std::string getCurrentBookName();

    // Auth
    static std::string hashPassword(const std::string& password);
    bool authenticateUser(const std::string& username, const std::string& password);
    long long registerUser(const std::string& username, const std::string& password);
    bool setCurrentUser(long long userId);

    // Categories
    std::vector<Category> getCategories(int type);
    long long addCategory(const std::string& name, int type);
    bool deleteCategory(long long categoryId);
    bool updateCategory(long long categoryId, const std::string& newName);

    // Records
    long long addRecord(int type, long long categoryId, double amount,
                        const std::string& recordTime, const std::string& remark,
                        const std::string& payWay);
    bool deleteRecord(long long recordId);
    std::vector<Record> queryRecords(const std::string& month = "",
                                      int type = 0, long long categoryId = -1,
                                      int page = 1, int pageSize = 50);
    int getRecordCount(const std::string& month = "", int type = 0, long long categoryId = -1);
    Record getRecord(long long recordId);

    // Dashboard
    double getTotalIncome(const std::string& month);
    double getTotalExpense(const std::string& month);
    std::vector<Record> getRecentRecords(int limit = 5);
    std::vector<std::pair<std::string, double>> getCategoryBreakdown(const std::string& month, int type);

    // Statistics
    MonthStats getMonthStats(const std::string& month);
    std::vector<std::pair<std::string, double>> getYearlyStats(int year);
    std::vector<std::pair<std::string, double>> getTopExpenses(const std::string& month, int limit = 5);
    struct MonthCompare {
        double income1, expense1, balance1;
        double income2, expense2, balance2;
        std::vector<std::pair<std::string, double>> topExpenses;
    };
    MonthCompare compareMonth(const std::string& month1, const std::string& month2);
    struct YearCompare {
        double income1, expense1, balance1;
        double income2, expense2, balance2;
    };
    YearCompare compareYear(int year1, int year2);

    // Budget
    bool setMonthBudget(const std::string& month, long long categoryId, double amount);
    double getMonthBudget(const std::string& month, long long categoryId = -1);
    std::vector<Budget> getMonthBudgets(const std::string& month);
    bool deleteMonthBudget(const std::string& month, long long categoryId);

    bool setYearBudget(int year, long long categoryId, double amount);
    double getYearBudget(int year, long long categoryId);
    std::vector<YearBudget> getYearBudgets(int year);
    bool deleteYearBudget(int year, long long categoryId);

    // Account Book
    std::vector<AccountBookInfo> getBooks();
    long long createBook(const std::string& name);
    bool renameBook(long long bookId, const std::string& newName);
    bool deleteBook(long long bookId);
    bool setCurrentBook(long long bookId);

    // Low-level (for server.cpp dynamic queries)
    bool execSQL(const std::string& sql);

    // Get expense for a specific category in a month
    double getCategoryExpense(const std::string& month, long long categoryId);
    // Batch: return all category expenses for a month (category_id -> amount)
    std::unordered_map<long long, double> getCategoryExpensesBatch(const std::string& month);

    // Utils
    static std::string getCurrentTimeStr();
    static std::string fmtMonth(int y, int m);
    static std::tuple<int, int, int> parseDate(const std::string& dateStr);
    static std::string fmt(double v);
    static std::string escape(const std::string& v);
};
