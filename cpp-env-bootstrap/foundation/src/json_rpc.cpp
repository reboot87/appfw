#include <foundation/json_rpc.h>

#include <unordered_map>

namespace appfw {

#ifdef APPFW_HAS_NLOHMANN

namespace {
json errorResponse(const json& id, int code, const std::string& message, const json& data) {
  json err = {{"code", code}, {"message", message}};
  if (!data.is_null()) err["data"] = data;
  return json{{"jsonrpc", "2.0"}, {"error", err}, {"id", id}};
}
} // namespace

struct JsonRpcDispatcher::Impl {
  std::unordered_map<std::string, Handler> handlers;

  json handleOne(const json& req) {
    const bool valid = req.is_object() && req.contains("jsonrpc") &&
                       req["jsonrpc"] == "2.0" && req.contains("method") &&
                       req["method"].is_string();
    if (!valid) {
      return errorResponse(nullptr, rpc::kInvalidRequest, "invalid request", nullptr);
    }

    const bool isNotif = !req.contains("id");
    const json id = isNotif ? json(nullptr) : req["id"];
    const std::string method = req["method"].get<std::string>();

    auto it = handlers.find(method);
    if (it == handlers.end()) {
      if (isNotif) return nullptr;
      return errorResponse(id, rpc::kMethodNotFound, "method not found: " + method, nullptr);
    }

    const json params = req.contains("params") ? req["params"] : json::object();
    try {
      json result = it->second(params);
      if (isNotif) return nullptr;
      return json{{"jsonrpc", "2.0"}, {"result", result}, {"id", id}};
    } catch (const RpcException& e) {
      if (isNotif) return nullptr;
      return errorResponse(id, e.code, e.what(), e.data);
    } catch (const std::exception& e) {
      if (isNotif) return nullptr;
      return errorResponse(id, rpc::kInternalError, e.what(), nullptr);
    }
  }
};

JsonRpcDispatcher::JsonRpcDispatcher() : impl_(std::make_unique<Impl>()) {}
JsonRpcDispatcher::~JsonRpcDispatcher() = default;

void JsonRpcDispatcher::registerMethod(const std::string& name, Handler handler) {
  impl_->handlers[name] = std::move(handler);
}

bool JsonRpcDispatcher::hasMethod(const std::string& name) const {
  return impl_->handlers.find(name) != impl_->handlers.end();
}

json JsonRpcDispatcher::handleMessage(const json& request) {
  if (request.is_array()) {
    if (request.empty()) {
      return errorResponse(nullptr, rpc::kInvalidRequest, "empty batch", nullptr);
    }
    json responses = json::array();
    for (const auto& item : request) {
      json r = impl_->handleOne(item);
      if (!r.is_null()) responses.push_back(std::move(r));
    }
    return responses.empty() ? json(nullptr) : responses; // 全 notification -> null
  }
  return impl_->handleOne(request);
}

std::string JsonRpcDispatcher::handle(const std::string& requestText) {
  const json parsed = json::parse(requestText, nullptr, false); // 不抛异常
  if (parsed.is_discarded()) {
    return errorResponse(nullptr, rpc::kParseError, "parse error", nullptr).dump();
  }
  const json response = handleMessage(parsed);
  return response.is_null() ? std::string() : response.dump();
}

#else // 桩：无 nlohmann，分发不可用但保证可编译。

struct JsonRpcDispatcher::Impl {};
JsonRpcDispatcher::JsonRpcDispatcher() : impl_(std::make_unique<Impl>()) {}
JsonRpcDispatcher::~JsonRpcDispatcher() = default;
void JsonRpcDispatcher::registerMethod(const std::string&, Handler) {}
bool JsonRpcDispatcher::hasMethod(const std::string&) const { return false; }
json JsonRpcDispatcher::handleMessage(const json&) { return json{}; }
std::string JsonRpcDispatcher::handle(const std::string&) { return {}; }

#endif

} // namespace appfw
