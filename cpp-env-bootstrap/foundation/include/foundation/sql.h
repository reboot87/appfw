#pragma once

// SQL 值类型与查询构造器：纯标准库，零第三方依赖，公开头可在任何构建配置下编译。
// 真正的 SQLite 交互在 foundation/src 内部（APPFW_HAS_SQLITE 开关），此处不暴露 sqlite3 符号。

#include <cstdint>
#include <initializer_list>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace appfw {

// 单值：覆盖 SQLite 的五类存储类型。blob 用 std::vector<uint8_t> 承载二进制。
class SqlValue {
 public:
  SqlValue() = default;                              // NULL
  SqlValue(std::nullptr_t) {}                        // NOLINT: 允许 NULL 字面量隐式转换
  SqlValue(int64_t v) : value_(v) {}                 // NOLINT
  SqlValue(int v) : value_(static_cast<int64_t>(v)) {}  // NOLINT: 整数字面量优先匹配
  SqlValue(double v) : value_(v) {}                  // NOLINT
  SqlValue(std::string v) : value_(std::move(v)) {}  // NOLINT
  SqlValue(std::string_view v) : value_(std::string(v)) {}  // NOLINT
  SqlValue(const char* v) : value_(std::string(v)) {}       // NOLINT
  SqlValue(std::vector<uint8_t> v) : value_(std::move(v)) {}  // NOLINT

  bool isNull() const { return std::holds_alternative<std::monostate>(value_); }
  bool isInt() const { return std::holds_alternative<int64_t>(value_); }
  bool isDouble() const { return std::holds_alternative<double>(value_); }
  bool isText() const { return std::holds_alternative<std::string>(value_); }
  bool isBlob() const { return std::holds_alternative<std::vector<uint8_t>>(value_); }

  int64_t asInt(int64_t fallback = 0) const {
    return isInt() ? std::get<int64_t>(value_) : fallback;
  }
  double asDouble(double fallback = 0.0) const {
    return isDouble() ? std::get<double>(value_) : fallback;
  }
  const std::string& asText() const {
    static const std::string kEmpty;
    return isText() ? std::get<std::string>(value_) : kEmpty;
  }
  const std::vector<uint8_t>& asBlob() const {
    static const std::vector<uint8_t> kEmpty;
    return isBlob() ? std::get<std::vector<uint8_t>>(value_) : kEmpty;
  }

 private:
  std::variant<std::monostate, int64_t, double, std::string, std::vector<uint8_t>>
      value_;
};

using SqlRow = std::vector<SqlValue>;
using SqlParams = std::vector<SqlValue>;

// 轻量查询构造器：覆盖常用单表 SELECT/INSERT/UPDATE/DELETE。
// 不支持 JOIN/子查询等复杂场景——需要时直接用 ISqliteDatabase::execute/query 传原始 SQL。
// 所有参数通过 ? 占位符位置绑定，杜绝 SQL 注入。
class SqlQuery {
 public:
  SqlQuery() = default;

  // ---- SELECT ----
  static SqlQuery select(std::string columns = "*") {
    SqlQuery q;
    q.kind_ = Kind::kSelect;
    q.columns_ = std::move(columns);
    return q;
  }
  SqlQuery& from(std::string table) {
    table_ = std::move(table);
    return *this;
  }
  // 多次调用以 AND 连接；condition 内自行写 ? 占位符并配套 bind()。
  SqlQuery& where(std::string condition) {
    if (!condition.empty()) {
      if (!where_.empty()) where_ += " AND ";
      where_ += std::move(condition);
    }
    return *this;
  }
  SqlQuery& orderBy(std::string clause) {
    orderBy_ = std::move(clause);
    return *this;
  }
  SqlQuery& limit(int64_t n) {
    limit_ = n;
    hasLimit_ = true;
    return *this;
  }
  SqlQuery& offset(int64_t n) {
    offset_ = n;
    hasOffset_ = true;
    return *this;
  }

  // ---- INSERT ----
  static SqlQuery insertInto(std::string table) {
    SqlQuery q;
    q.kind_ = Kind::kInsert;
    q.table_ = std::move(table);
    return q;
  }
  // 列名逗号分隔字符串，如 "a, b"。为空则省略列清单。
  SqlQuery& columns(std::string cols) {
    columns_ = std::move(cols);
    return *this;
  }
  // 同时确定占位符个数并绑定参数：VALUES (?, ?, ...)。
  SqlQuery& values(std::initializer_list<SqlValue> vals) {
    insertValues_.assign(vals.begin(), vals.end());
    return *this;
  }

  // ---- UPDATE ----
  static SqlQuery update(std::string table) {
    SqlQuery q;
    q.kind_ = Kind::kUpdate;
    q.table_ = std::move(table);
    return q;
  }
  // 赋值片段，如 "a = ?"；多个 set 以逗号连接，配套 bind()。
  SqlQuery& set(std::string assignment) {
    if (!assignment.empty()) {
      if (!set_.empty()) set_ += ", ";
      set_ += std::move(assignment);
    }
    return *this;
  }

  // ---- DELETE ----
  static SqlQuery deleteFrom(std::string table) {
    SqlQuery q;
    q.kind_ = Kind::kDelete;
    q.table_ = std::move(table);
    return q;
  }

  // 追加位置参数（按调用顺序对应 ?）。
  SqlQuery& bind(SqlValue v) {
    params_.push_back(std::move(v));
    return *this;
  }

  // 生成最终 SQL（幂等，每次重新拼装）。
  std::string sql() const {
    switch (kind_) {
      case Kind::kSelect: {
        std::string s = "SELECT " + columns_ + " FROM " + table_;
        if (!where_.empty()) s += " WHERE " + where_;
        if (!orderBy_.empty()) s += " ORDER BY " + orderBy_;
        if (hasLimit_) s += " LIMIT " + std::to_string(limit_);
        if (hasOffset_) s += " OFFSET " + std::to_string(offset_);
        return s;
      }
      case Kind::kInsert: {
        std::string s = "INSERT INTO " + table_;
        if (!columns_.empty()) s += "(" + columns_ + ")";
        s += " VALUES(";
        for (std::size_t i = 0; i < insertValues_.size(); ++i) {
          if (i != 0) s += ",";
          s += "?";
        }
        s += ")";
        return s;
      }
      case Kind::kUpdate: {
        std::string s = "UPDATE " + table_ + " SET " + set_;
        if (!where_.empty()) s += " WHERE " + where_;
        return s;
      }
      case Kind::kDelete: {
        std::string s = "DELETE FROM " + table_;
        if (!where_.empty()) s += " WHERE " + where_;
        return s;
      }
    }
    return std::string();
  }

  // 全部绑定参数（insert 的 values 在前，随后是 bind() 追加的 where/set 参数）。
  SqlParams params() const {
    SqlParams out;
    out.reserve(insertValues_.size() + params_.size());
    out.insert(out.end(), insertValues_.begin(), insertValues_.end());
    out.insert(out.end(), params_.begin(), params_.end());
    return out;
  }

 private:
  enum class Kind { kSelect, kInsert, kUpdate, kDelete };
  Kind kind_ = Kind::kSelect;
  std::string columns_;
  std::string table_;
  std::string where_;
  std::string orderBy_;
  std::string set_;
  int64_t limit_ = 0;
  int64_t offset_ = 0;
  bool hasLimit_ = false;
  bool hasOffset_ = false;
  SqlParams insertValues_;  // INSERT 行值（也计入 params）
  SqlParams params_;        // where/set 绑定参数
};

}  // namespace appfw
