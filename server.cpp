#include "db_sqlite.h"
#include "httplib.h"
#include "json.hpp"
#include <iostream>
#include <fstream>
#include <sstream>
#include <chrono>
#include <cstdlib>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

using json = nlohmann::json;
using namespace std;

Database g_db;

json success(const json& data = json::object()) {
    json j;
    j["ok"] = true;
    if (!data.empty()) j["data"] = data;
    return j;
}

json error(const string& msg) {
    json j;
    j["ok"] = false;
    j["message"] = msg;
    return j;
}

// ── Helper: serve static files ──
void serveStaticFile(const string& path, httplib::Response& res) {
    string fullPath = string("web") + (path.empty() || path[0] != '/' ? "/" : "") + path;
    if (fullPath.back() == '/') fullPath += "index.html";

    // Security: prevent directory traversal
    if (fullPath.find("..") != string::npos) {
        res.status = 403;
        return;
    }

    ifstream f(fullPath, ios::binary);
    if (!f) {
        // SPA fallback: serve index.html
        ifstream idx("web/index.html", ios::binary);
        if (!idx) { res.status = 404; return; }
        stringstream ss; ss << idx.rdbuf();
        res.set_content(ss.str(), "text/html; charset=utf-8");
        return;
    }
    stringstream ss; ss << f.rdbuf();
    string content = ss.str();
    string ext = fullPath.substr(fullPath.find_last_of('.'));
    if (ext == ".html") res.set_content(content, "text/html; charset=utf-8");
    else if (ext == ".css") res.set_content(content, "text/css; charset=utf-8");
    else if (ext == ".js") res.set_content(content, "application/javascript; charset=utf-8");
    else res.set_content(content, "application/octet-stream");
}

int main() {
#ifdef _WIN32
    // Set console to UTF-8 to display Chinese correctly
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);
#endif
    httplib::Server svr;

    // ── Pre-routing: CORS + static files ──
    svr.set_pre_routing_handler([](const httplib::Request& req, httplib::Response& res) {
        res.set_header("Access-Control-Allow-Origin", "*");
        res.set_header("Access-Control-Allow-Methods", "GET,POST,PUT,DELETE,OPTIONS");
        res.set_header("Access-Control-Allow-Headers", "Content-Type");
        if (req.method == "OPTIONS") return httplib::Server::HandlerResponse::Handled;

        // Serve static files for non-API GET requests
        if (req.method == "GET" && req.path.find("/api/") != 0) {
            serveStaticFile(req.path, res);
            return httplib::Server::HandlerResponse::Handled;
        }

        return httplib::Server::HandlerResponse::Unhandled;
    });

    // ═══════════════════════════════════════
    //  Auth API
    // ═══════════════════════════════════════
    svr.Post("/api/auth/login", [](const httplib::Request& req, httplib::Response& res) {
        try {
            // Rate limiting
            static unordered_map<string, pair<int, time_t>> loginAttempts;
            string ip = req.remote_addr;
            auto now = time(nullptr);
            auto& entry = loginAttempts[ip];
            if (entry.second > 0 && now - entry.second >= 300) { entry.first = 0; entry.second = 0; }
            if (entry.first >= 5) {
                int wait = 300 - (int)(now - entry.second);
                res.set_content(error("登录尝试过多，请等待 " + to_string(wait) + " 秒后重试").dump(), "application/json");
                return;
            }

            auto j = json::parse(req.body);
            string username = j["username"].get<string>();
            string password = j["password"].get<string>();
            if (username.empty() || username.length() > 30) { res.set_content(error("用户名无效").dump(), "application/json"); return; }
            if (password.empty() || password.length() > 128) { res.set_content(error("密码无效").dump(), "application/json"); return; }
            if (g_db.authenticateUser(username, password)) {
                entry.first = 0; entry.second = 0;
                res.set_content(success({{"user_id", g_db.getCurrentUserId()}, {"username", username}}).dump(), "application/json");
            } else {
                entry.first++; if (entry.second == 0) entry.second = now;
                res.set_content(error("用户名或密码错误").dump(), "application/json");
            }
        } catch (exception& e) {
            res.set_content(error("登录失败: " + string(e.what())).dump(), "application/json");
        }
    });

    svr.Post("/api/auth/register", [](const httplib::Request& req, httplib::Response& res) {
        try {
            auto j = json::parse(req.body);
            string username = j["username"].get<string>();
            string password = j["password"].get<string>();
            if (username.empty() || username.length() > 30) { res.set_content(error("用户名无效").dump(), "application/json"); return; }
            if (password.length() < 3 || password.length() > 128) { res.set_content(error("密码长度无效").dump(), "application/json"); return; }
            long long userId = g_db.registerUser(username, password);
            if (userId < 0) { res.set_content(error("注册失败，用户名可能已存在").dump(), "application/json"); return; }
            g_db.setCurrentUser(userId);
            res.set_content(success({{"user_id", userId}, {"username", username}}).dump(), "application/json");
        } catch (exception& e) {
            res.set_content(error("注册失败: " + string(e.what())).dump(), "application/json");
        }
    });

    svr.Get("/api/auth/check", [](const httplib::Request&, httplib::Response& res) {
        json result;
        result["user_id"] = g_db.getCurrentUserId();
        res.set_content(success(result).dump(), "application/json");
    });

    // ═══════════════════════════════════════
    //  Dashboard API
    // ═══════════════════════════════════════
    svr.Get("/api/dashboard", [](const httplib::Request& req, httplib::Response& res) {
        try {
            string month = req.has_param("month") ? req.get_param_value("month") : Database::getCurrentTimeStr().substr(0, 7);
            double totalIncome = g_db.getTotalIncome(month);
            double totalExpense = g_db.getTotalExpense(month);
            auto recent = g_db.getRecentRecords(5);
            auto incomeBreakdown = g_db.getCategoryBreakdown(month, 1);
            auto expenseBreakdown = g_db.getCategoryBreakdown(month, 2);
            auto topExpenses = g_db.getTopExpenses(month, 5);
            auto dailyExpense = g_db.getMonthStats(month).dailyExpense;

            json j;
            j["total_income"] = totalIncome;
            j["total_expense"] = totalExpense;
            j["balance"] = totalIncome - totalExpense;
            j["month"] = month;
            j["current_book_name"] = g_db.getCurrentBookName();

            json recs = json::array();
            for (auto& r : recent) {
                json item;
                item["id"] = r.recordId;
                item["type"] = r.type;
                item["category_name"] = r.categoryName;
                item["amount"] = r.amount;
                item["record_time"] = r.recordTime;
                item["remark"] = r.remark;
                item["pay_way"] = r.payWay;
                recs.push_back(item);
            }
            j["recent_records"] = recs;

            json inArr = json::array();
            for (auto& p : incomeBreakdown) { json item; item["name"] = p.first; item["amount"] = p.second; inArr.push_back(item); }
            j["income_breakdown"] = inArr;

            json exArr = json::array();
            for (auto& p : expenseBreakdown) { json item; item["name"] = p.first; item["amount"] = p.second; exArr.push_back(item); }
            j["expense_breakdown"] = exArr;

            json topArr = json::array();
            for (auto& p : topExpenses) { json item; item["name"] = p.first; item["amount"] = p.second; topArr.push_back(item); }
            j["top_expenses"] = topArr;

            json dailyArr = json::array();
            for (auto& p : dailyExpense) { json item; item["name"] = p.first; item["amount"] = p.second; dailyArr.push_back(item); }
            j["daily_expense"] = dailyArr;

            // Budget info
            double budgetTotal = g_db.getMonthBudget(month, 0);
            j["budget_total"] = budgetTotal;
            if (budgetTotal > 0) {
                double budgetSpent = g_db.getTotalExpense(month);
                j["budget_spent"] = budgetSpent;
                j["budget_remaining"] = budgetTotal - budgetSpent;
                j["budget_used_pct"] = (double)(int)(budgetSpent / budgetTotal * 100);
            }

            // Last month comparison
            int y = stoi(month.substr(0, 4)), m = stoi(month.substr(5, 2));
            string lastMonth = (m == 1) ? to_string(y-1) + "-12" : month.substr(0, 4) + "-" + (m < 11 ? "0" : "") + to_string(m-1);
            j["last_month"] = lastMonth;
            j["last_income"] = g_db.getTotalIncome(lastMonth);
            j["last_expense"] = g_db.getTotalExpense(lastMonth);

            res.set_content(success(j).dump(), "application/json");
        } catch (exception& e) {
            res.set_content(error("获取仪表盘数据失败").dump(), "application/json");
        }
    });

    // ═══════════════════════════════════════
    //  Records API
    // ═══════════════════════════════════════
    svr.Get("/api/records", [](const httplib::Request& req, httplib::Response& res) {
        try {
            string month = req.has_param("month") ? req.get_param_value("month") : "";
            int type = req.has_param("type") ? stoi(req.get_param_value("type")) : 0;
            int page = req.has_param("page") ? stoi(req.get_param_value("page")) : 1;
            int size = req.has_param("size") ? stoi(req.get_param_value("size")) : 50;
            page = max(1, page); size = max(1, min(100, size));
            auto records = g_db.queryRecords(month, type, -1, page, size);
            int total = g_db.getRecordCount(month, type, -1);
            json arr = json::array();
            for (auto& r : records) {
                json item;
                item["id"] = r.recordId;
                item["type"] = r.type;
                item["category_id"] = r.categoryId;
                item["category_name"] = r.categoryName;
                item["amount"] = r.amount;
                item["record_time"] = r.recordTime;
                item["remark"] = r.remark;
                item["pay_way"] = r.payWay;
                item["create_time"] = r.createTime;
                arr.push_back(item);
            }
            json data;
            data["records"] = arr;
            data["total"] = total;
            data["page"] = page;
            data["page_size"] = size;
            data["total_pages"] = (total + size - 1) / size;
            res.set_content(success(data).dump(), "application/json");
        } catch (exception& e) {
            res.set_content(error("获取记录失败").dump(), "application/json");
        }
    });

    svr.Get("/api/record/(\\d+)", [](const httplib::Request& req, httplib::Response& res) {
        try {
            long long id = stoll(req.matches[1]);
            Record r = g_db.getRecord(id);
            if (r.recordId <= 0) { res.set_content(error("记录不存在").dump(), "application/json"); return; }
            json j;
            j["id"] = r.recordId; j["type"] = r.type;
            j["category_id"] = r.categoryId; j["category_name"] = r.categoryName;
            j["amount"] = r.amount; j["record_time"] = r.recordTime;
            j["remark"] = r.remark; j["pay_way"] = r.payWay;
            res.set_content(success(j).dump(), "application/json");
        } catch (exception& e) {
            res.set_content(error("参数错误").dump(), "application/json");
        }
    });

    svr.Post("/api/record", [](const httplib::Request& req, httplib::Response& res) {
        try {
            auto j = json::parse(req.body);
            int type = j["type"].get<int>();
            long long catId = j["category_id"].get<long long>();
            double amount = j["amount"].get<double>();
            string time = j.value("record_time", Database::getCurrentTimeStr());
            string remark = j.value("remark", "");
            string payWay = j.value("pay_way", "");
            if (type != 1 && type != 2) { res.set_content(error("类型无效").dump(), "application/json"); return; }
            if (amount <= 0 || amount > 999999999) { res.set_content(error("金额无效").dump(), "application/json"); return; }
            long long id = g_db.addRecord(type, catId, amount, time, remark, payWay);
            if (id < 0) { res.set_content(error("添加失败").dump(), "application/json"); return; }
            json result = {{"id", id}};
            // Budget alert
            if (type == 2) {
                string month = time.substr(0, 7);
                double catBudget = g_db.getMonthBudget(month, catId);
                if (catBudget > 0) {
                    double catSpent = g_db.getCategoryExpense(month, catId);
                    double pct = catSpent / catBudget * 100;
                    if (catSpent > catBudget) result["alert"] = "分类预算已超支";
                    else if (pct >= 80) result["alert"] = "分类预算已使用 " + to_string((int)pct) + "%";
                }
                double totalBudget = g_db.getMonthBudget(month, 0);
                if (totalBudget > 0) {
                    double totalSpent = g_db.getTotalExpense(month);
                    double pct = totalSpent / totalBudget * 100;
                    if (totalSpent > totalBudget)
                        result["alert"] = (result.contains("alert") ? string(result["alert"]) + "；" : "") + "总预算已超支";
                    else if (pct >= 80 && !result.contains("alert"))
                        result["alert"] = "总预算已使用 " + to_string((int)pct) + "%";
                }
            }
            res.set_content(success(result).dump(), "application/json");
        } catch (exception& e) {
            res.set_content(error("参数错误: " + string(e.what())).dump(), "application/json");
        }
    });

    svr.Put("/api/record/(\\d+)", [](const httplib::Request& req, httplib::Response& res) {
        try {
            long long id = stoll(req.matches[1]);
            auto j = json::parse(req.body);
            auto old = g_db.getRecord(id);
            if (old.recordId <= 0) { res.set_content(error("记录不存在").dump(), "application/json"); return; }
            int type = j.value("type", old.type);
            long long catId = j.value("category_id", old.categoryId);
            double amount = j.value("amount", old.amount);
            string time = j.value("record_time", old.recordTime);
            string remark = j.value("remark", old.remark);
            string payWay = j.value("pay_way", old.payWay);
            g_db.deleteRecord(id);
            long long newId = g_db.addRecord(type, catId, amount, time, remark, payWay);
            res.set_content(success({{"id", newId}}).dump(), "application/json");
        } catch (exception& e) {
            res.set_content(error("参数错误").dump(), "application/json");
        }
    });

    svr.Delete("/api/record/(\\d+)", [](const httplib::Request& req, httplib::Response& res) {
        try {
            long long id = stoll(req.matches[1]);
            if (g_db.deleteRecord(id))
                res.set_content(success().dump(), "application/json");
            else
                res.set_content(error("删除失败").dump(), "application/json");
        } catch (exception& e) {
            res.set_content(error("参数错误").dump(), "application/json");
        }
    });

    // ═══════════════════════════════════════
    //  CSV Export
    // ═══════════════════════════════════════
    svr.Get("/api/csv-export", [](const httplib::Request& req, httplib::Response& res) {
        try {
            string month = req.has_param("month") ? req.get_param_value("month") : Database::getCurrentTimeStr().substr(0, 7);
            auto records = g_db.queryRecords(month, 0, -1, 1, 10000);
            string csv = "\xEF\xBB\xBF";
            csv += "类型,分类,金额,日期,支付方式,备注\n";
            for (auto& r : records) {
                string typeStr = (r.type == 1) ? "收入" : "支出";
                auto esc = [](const string& s) -> string {
                    if (s.find(',') == string::npos && s.find('"') == string::npos && s.find('\n') == string::npos) return s;
                    string out = s;
                    size_t p = 0;
                    while ((p = out.find('"', p)) != string::npos) { out.insert(p, "\""); p += 2; }
                    return "\"" + out + "\"";
                };
                csv += typeStr + "," + esc(r.categoryName) + "," + to_string(r.amount) + "," + r.recordTime + "," + esc(r.payWay) + "," + esc(r.remark) + "\n";
            }
            res.set_content(csv, "text/csv; charset=utf-8");
            res.set_header("Content-Disposition", "attachment; filename=\"" + month + "_export.csv\"");
        } catch (exception& e) {
            res.set_content(error(string("导出失败: ") + e.what()).dump(), "application/json");
        }
    });

    // ═══════════════════════════════════════
    //  Categories API
    // ═══════════════════════════════════════
    svr.Get("/api/categories", [](const httplib::Request& req, httplib::Response& res) {
        try {
            string typeStr = req.has_param("type") ? req.get_param_value("type") : "0";
            int type = stoi(typeStr);
            auto cats = g_db.getCategories(type);
            json arr = json::array();
            for (auto& c : cats) {
                json j; j["id"] = c.categoryId; j["name"] = c.categoryName; j["type"] = c.type;
                arr.push_back(j);
            }
            res.set_content(success(arr).dump(), "application/json");
        } catch (exception& e) {
            res.set_content(error("参数错误: " + string(e.what())).dump(), "application/json");
        }
    });

    svr.Post("/api/category", [](const httplib::Request& req, httplib::Response& res) {
        try {
            auto j = json::parse(req.body);
            string name = j["name"].get<string>();
            int type = j["type"].get<int>();
            if (name.empty() || name.length() > 20) { res.set_content(error("分类名称无效").dump(), "application/json"); return; }
            if (type != 1 && type != 2) { res.set_content(error("类型无效").dump(), "application/json"); return; }
            long long id = g_db.addCategory(name, type);
            if (id < 0) { res.set_content(error("添加失败，可能已存在同名分类").dump(), "application/json"); return; }
            res.set_content(success({{"id", id}}).dump(), "application/json");
        } catch (exception& e) {
            res.set_content(error("参数错误").dump(), "application/json");
        }
    });

    svr.Put("/api/category/(\\d+)", [](const httplib::Request& req, httplib::Response& res) {
        try {
            long long id = stoll(req.matches[1]);
            auto j = json::parse(req.body);
            string name = j["name"].get<string>();
            if (name.empty() || name.length() > 20) { res.set_content(error("分类名称无效").dump(), "application/json"); return; }
            if (g_db.updateCategory(id, name))
                res.set_content(success().dump(), "application/json");
            else
                res.set_content(error("修改失败").dump(), "application/json");
        } catch (exception& e) {
            res.set_content(error("参数错误").dump(), "application/json");
        }
    });

    svr.Delete("/api/category/(\\d+)", [](const httplib::Request& req, httplib::Response& res) {
        try {
            long long id = stoll(req.matches[1]);
            if (g_db.deleteCategory(id))
                res.set_content(success().dump(), "application/json");
            else
                res.set_content(error("删除失败，可能该分类下还有记录").dump(), "application/json");
        } catch (exception& e) {
            res.set_content(error("参数错误").dump(), "application/json");
        }
    });

    // ═══════════════════════════════════════
    //  Statistics API
    // ═══════════════════════════════════════
    svr.Get("/api/statistics/month", [](const httplib::Request& req, httplib::Response& res) {
        try {
            string month = req.has_param("month") ? req.get_param_value("month") : Database::getCurrentTimeStr().substr(0, 7);
            auto stats = g_db.getMonthStats(month);
            json j;
            j["total_income"] = stats.totalIncome;
            j["total_expense"] = stats.totalExpense;
            j["balance"] = stats.balance;
            json incArr = json::array();
            for (auto& p : stats.incomeByCategory) { json item; item["name"] = p.first; item["amount"] = p.second; incArr.push_back(item); }
            j["income_by_category"] = incArr;
            json expArr = json::array();
            for (auto& p : stats.expenseByCategory) { json item; item["name"] = p.first; item["amount"] = p.second; expArr.push_back(item); }
            j["expense_by_category"] = expArr;
            json dailyArr = json::array();
            for (auto& p : stats.dailyExpense) { json item; item["name"] = p.first; item["amount"] = p.second; dailyArr.push_back(item); }
            j["daily_expense"] = dailyArr;
            double budgetTotal = g_db.getMonthBudget(month, 0);
            j["budget_total"] = budgetTotal;
            if (budgetTotal > 0) j["budget_remaining"] = budgetTotal - g_db.getTotalExpense(month);
            res.set_content(success(j).dump(), "application/json");
        } catch (exception& e) {
            res.set_content(error("获取统计失败").dump(), "application/json");
        }
    });

    svr.Get("/api/statistics/year", [](const httplib::Request& req, httplib::Response& res) {
        try {
            int year = req.has_param("year") ? stoi(req.get_param_value("year")) : stoi(Database::getCurrentTimeStr().substr(0, 4));
            auto yearlyStats = g_db.getYearlyStats(year);
            json j;
            json monthArr = json::array();
            double totalExpense = 0;
            for (auto& p : yearlyStats) {
                json item; item["name"] = p.first; item["amount"] = p.second;
                monthArr.push_back(item);
                totalExpense += p.second;
            }
            j["monthly_expense"] = monthArr;
            j["total_expense"] = totalExpense;
            double budgetTotal = 0;
            auto budgets = g_db.getYearBudgets(year);
            for (auto& b : budgets) budgetTotal += b.budgetMoney;
            j["budget_total"] = budgetTotal;
            res.set_content(success(j).dump(), "application/json");
        } catch (exception& e) {
            res.set_content(error("获取年度统计失败").dump(), "application/json");
        }
    });

    svr.Get("/api/statistics/compare/month", [](const httplib::Request& req, httplib::Response& res) {
        try {
            string m1 = req.get_param_value("month1");
            string m2 = req.get_param_value("month2");
            auto cmp = g_db.compareMonth(m1, m2);
            json j;
            j["income1"] = cmp.income1; j["expense1"] = cmp.expense1; j["balance1"] = cmp.balance1;
            j["income2"] = cmp.income2; j["expense2"] = cmp.expense2; j["balance2"] = cmp.balance2;
            json topArr = json::array();
            for (auto& p : cmp.topExpenses) { json item; item["name"] = p.first; item["amount"] = p.second; topArr.push_back(item); }
            j["top_expenses"] = topArr;
            res.set_content(success(j).dump(), "application/json");
        } catch (exception& e) {
            res.set_content(error("对比失败").dump(), "application/json");
        }
    });

    svr.Get("/api/statistics/compare/year", [](const httplib::Request& req, httplib::Response& res) {
        try {
            int y1 = stoi(req.get_param_value("year1"));
            int y2 = stoi(req.get_param_value("year2"));
            auto cmp = g_db.compareYear(y1, y2);
            json j;
            j["income1"] = cmp.income1; j["expense1"] = cmp.expense1; j["balance1"] = cmp.balance1;
            j["income2"] = cmp.income2; j["expense2"] = cmp.expense2; j["balance2"] = cmp.balance2;
            res.set_content(success(j).dump(), "application/json");
        } catch (exception& e) {
            res.set_content(error("对比失败").dump(), "application/json");
        }
    });

    // ═══════════════════════════════════════
    //  Budget API
    // ═══════════════════════════════════════
    svr.Get("/api/budget/month", [](const httplib::Request& req, httplib::Response& res) {
        try {
            string month = req.has_param("month") ? req.get_param_value("month") : Database::getCurrentTimeStr().substr(0, 7);
            auto budgets = g_db.getMonthBudgets(month);
            json arr = json::array();
            double totalSpent = 0;
            for (auto& b : budgets) {
                json item;
                item["id"] = b.budgetId;
                item["category_id"] = b.categoryId;
                item["category_name"] = b.categoryName;
                item["amount"] = b.budgetMoney;
                double spent = g_db.getCategoryExpense(month, b.categoryId);
                item["spent"] = spent;
                item["remaining"] = b.budgetMoney - spent;
                arr.push_back(item);
                totalSpent += spent;
            }
            json data;
            data["budgets"] = arr;
            data["total_spent"] = totalSpent;
            res.set_content(success(data).dump(), "application/json");
        } catch (exception& e) {
            res.set_content(error("获取预算失败").dump(), "application/json");
        }
    });

    svr.Post("/api/budget/month", [](const httplib::Request& req, httplib::Response& res) {
        try {
            auto j = json::parse(req.body);
            string month = j["month"].get<string>();
            long long catId = j["category_id"].get<long long>();
            double amount = j["amount"].get<double>();
            if (g_db.setMonthBudget(month, catId, amount))
                res.set_content(success().dump(), "application/json");
            else
                res.set_content(error("设置失败").dump(), "application/json");
        } catch (exception& e) {
            res.set_content(error("参数错误").dump(), "application/json");
        }
    });

    svr.Post("/api/budget/month/delete", [](const httplib::Request& req, httplib::Response& res) {
        try {
            auto j = json::parse(req.body);
            string month = j["month"].get<string>();
            long long catId = j["category_id"].get<long long>();
            if (g_db.deleteMonthBudget(month, catId))
                res.set_content(success().dump(), "application/json");
            else
                res.set_content(error("删除失败").dump(), "application/json");
        } catch (exception& e) {
            res.set_content(error("参数错误").dump(), "application/json");
        }
    });

    svr.Get("/api/budget/year", [](const httplib::Request& req, httplib::Response& res) {
        try {
            int year = req.has_param("year") ? stoi(req.get_param_value("year")) : stoi(Database::getCurrentTimeStr().substr(0, 4));
            auto budgets = g_db.getYearBudgets(year);
            json arr = json::array();
            double total = 0, totalSpent = 0;
            for (auto& b : budgets) {
                json item;
                item["id"] = b.budgetId;
                item["category_id"] = b.categoryId;
                item["category_name"] = b.categoryName;
                item["amount"] = b.budgetMoney;
                double spent = g_db.getCategoryExpense(to_string(year), b.categoryId);
                item["spent"] = spent;
                item["remaining"] = b.budgetMoney - spent;
                item["progress_pct"] = b.budgetMoney > 0 ? (spent / b.budgetMoney * 100.0) : 0;
                arr.push_back(item);
                total += b.budgetMoney;
                totalSpent += spent;
            }
            json data;
            data["budgets"] = arr;
            data["total_budget"] = total;
            data["total_spent"] = totalSpent;
            data["total_remaining"] = total - totalSpent;
            data["total_progress_pct"] = total > 0 ? (totalSpent / total * 100.0) : 0;
            res.set_content(success(data).dump(), "application/json");
        } catch (exception& e) {
            res.set_content(error("获取年度预算失败").dump(), "application/json");
        }
    });

    svr.Post("/api/budget/year", [](const httplib::Request& req, httplib::Response& res) {
        try {
            auto j = json::parse(req.body);
            int year = j["year"].get<int>();
            long long catId = j["category_id"].get<long long>();
            double amount = j["amount"].get<double>();
            if (g_db.setYearBudget(year, catId, amount))
                res.set_content(success().dump(), "application/json");
            else
                res.set_content(error("设置失败").dump(), "application/json");
        } catch (exception& e) {
            res.set_content(error("参数错误").dump(), "application/json");
        }
    });

    svr.Post("/api/budget/year/delete", [](const httplib::Request& req, httplib::Response& res) {
        try {
            auto j = json::parse(req.body);
            int year = j["year"].get<int>();
            long long catId = j["category_id"].get<long long>();
            if (g_db.deleteYearBudget(year, catId))
                res.set_content(success().dump(), "application/json");
            else
                res.set_content(error("删除失败").dump(), "application/json");
        } catch (exception& e) {
            res.set_content(error("参数错误").dump(), "application/json");
        }
    });

    // ═══════════════════════════════════════
    //  Account Book API
    // ═══════════════════════════════════════
    svr.Get("/api/books", [](const httplib::Request&, httplib::Response& res) {
        try {
            auto books = g_db.getBooks();
            json arr = json::array();
            for (auto& b : books) {
                json item;
                item["id"] = b.bookId;
                item["name"] = b.bookName;
                item["is_default"] = b.isDefault;
                arr.push_back(item);
            }
            json data;
            data["books"] = arr;
            data["current_id"] = g_db.getCurrentBookId();
            data["current_name"] = g_db.getCurrentBookName();
            res.set_content(success(data).dump(), "application/json");
        } catch (exception& e) {
            res.set_content(error("获取账本失败").dump(), "application/json");
        }
    });

    svr.Post("/api/book", [](const httplib::Request& req, httplib::Response& res) {
        try {
            auto j = json::parse(req.body);
            string name = j["name"].get<string>();
            if (name.empty() || name.length() > 30) { res.set_content(error("账本名称无效").dump(), "application/json"); return; }
            long long id = g_db.createBook(name);
            if (id < 0) { res.set_content(error("创建失败").dump(), "application/json"); return; }
            g_db.setCurrentBook(id);
            res.set_content(success({{"id", id}}).dump(), "application/json");
        } catch (exception& e) {
            res.set_content(error("参数错误").dump(), "application/json");
        }
    });

    svr.Post("/api/book/(\\d+)/switch", [](const httplib::Request& req, httplib::Response& res) {
        try {
            long long id = stoll(req.matches[1]);
            if (g_db.setCurrentBook(id))
                res.set_content(success().dump(), "application/json");
            else
                res.set_content(error("切换失败").dump(), "application/json");
        } catch (exception& e) {
            res.set_content(error("参数错误").dump(), "application/json");
        }
    });

    svr.Put("/api/book/(\\d+)", [](const httplib::Request& req, httplib::Response& res) {
        try {
            long long id = stoll(req.matches[1]);
            auto j = json::parse(req.body);
            string name = j["name"].get<string>();
            if (name.empty() || name.length() > 30) { res.set_content(error("名称无效").dump(), "application/json"); return; }
            if (g_db.renameBook(id, name))
                res.set_content(success().dump(), "application/json");
            else
                res.set_content(error("修改失败").dump(), "application/json");
        } catch (exception& e) {
            res.set_content(error("参数错误").dump(), "application/json");
        }
    });

    svr.Delete("/api/book/(\\d+)", [](const httplib::Request& req, httplib::Response& res) {
        try {
            long long id = stoll(req.matches[1]);
            if (g_db.deleteBook(id))
                res.set_content(success().dump(), "application/json");
            else
                res.set_content(error("删除失败，不能删除当前账本").dump(), "application/json");
        } catch (exception& e) {
            res.set_content(error("参数错误").dump(), "application/json");
        }
    });

    // ═══════════════════════════════════════
    //  Database Setup
    // ═══════════════════════════════════════
    string dbPath = "account.db";
    ifstream cfgFile("config.json");
    if (cfgFile.good()) {
        try {
            json cfg = json::parse(cfgFile);
            if (cfg.contains("db_path")) dbPath = cfg["db_path"].get<string>();
        } catch (...) {}
    }
    if (!g_db.open(dbPath)) {
        cerr << "Failed to open database: " << dbPath << endl;
        return 1;
    }
    g_db.initTables();

    // ═══════════════════════════════════════
    //  Start Server
    // ═══════════════════════════════════════
    int port = 8080;
    cfgFile.clear();
    cfgFile.seekg(0);
    if (cfgFile.good()) {
        try {
            json cfg = json::parse(cfgFile);
            if (cfg.contains("port")) port = cfg["port"].get<int>();
        } catch (...) {}
    }
    char* envPort = getenv("PORT");
    if (envPort) port = max(1, min(65535, atoi(envPort)));
    port = max(1, min(65535, port));

    cout << "========================================" << endl;
    cout << "  理财记账小助手 已启动" << endl;
    cout << "  http://localhost:" << port << endl;
    cout << "========================================" << endl;

    if (!svr.listen("0.0.0.0", port)) {
        cerr << "Failed to start server on port " << port << endl;
        return 1;
    }
    return 0;
}
