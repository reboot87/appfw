#pragma once

// 仅 foundation/src 内部使用：从公开的 ISqliteDatabase 取出底层 sqlite3* 句柄，
// 供 KV 共享连接等场景复用。不进入公开 include 目录，core/plugins/tests 看不到它。
// 前置声明 sqlite3 即可，避免在此头引入第三方头。

struct sqlite3;

namespace appfw {

class ISqliteDatabase;

namespace internal {

// 返回 db 持有的原始句柄；调用方不得 close（生命周期归 ISqliteDatabase）。
sqlite3* dbHandle(ISqliteDatabase& db);

}  // namespace internal
}  // namespace appfw
