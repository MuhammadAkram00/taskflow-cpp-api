#include <algorithm>
#include <charconv>
#include <cctype>
#include <iostream>
#include <limits>
#include <set>
#include "httplib.h"
#include "database.hpp"

struct ApiError : std::runtime_error {
    int status;
    ApiError(int code, const std::string& message) : std::runtime_error(message), status(code) {}
};

void respond(httplib::Response& response, const Json& body, int status = 200) {
    response.status = status;
    response.set_content(body.dump(), "application/json; charset=utf-8");
}

std::int64_t number(const std::string& value, std::int64_t minimum, std::int64_t maximum) {
    std::int64_t parsed = 0;
    const auto result = std::from_chars(value.data(), value.data() + value.size(), parsed);
    if (value.empty() || !std::all_of(value.begin(), value.end(), [](unsigned char c) {
            return c >= '0' && c <= '9';
        }) || result.ec != std::errc{} || result.ptr != value.data() + value.size() ||
        parsed < minimum || parsed > maximum)
        throw ApiError(400, "Expected an integer between " + std::to_string(minimum) +
                            " and " + std::to_string(maximum));
    return parsed;
}

Json input_body(const httplib::Request& request, bool patch = false) {
    auto content_type = request.get_header_value("Content-Type");
    content_type = content_type.substr(0, content_type.find(';'));
    std::transform(content_type.begin(), content_type.end(), content_type.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (content_type != "application/json") throw ApiError(415, "Use Content-Type: application/json");
    Json input;
    try { input = Json::parse(request.body); }
    catch (const Json::parse_error&) { throw ApiError(400, "Malformed JSON body"); }
    if (!input.is_object() || input.empty()) throw ApiError(400, "Expected a non-empty JSON object");
    for (const auto& item : input.items()) {
        if (item.key() != "title" && item.key() != "description" && item.key() != "completed")
            throw ApiError(400, "Unknown field: " + item.key());
    }
    if (!patch && !input.contains("title")) throw ApiError(400, "title is required");
    if (input.contains("title")) {
        if (!input["title"].is_string()) throw ApiError(400, "title must be a string");
        auto title = input["title"].get<std::string>();
        const auto first = title.find_first_not_of(" \t\r\n");
        const auto last = title.find_last_not_of(" \t\r\n");
        title = first == std::string::npos ? "" : title.substr(first, last - first + 1);
        if (title.empty() || title.size() > 120 ||
            std::any_of(title.begin(), title.end(), [](unsigned char c) { return c < 32 || c == 127; }))
            throw ApiError(400, "title must be 1-120 UTF-8 bytes without control characters");
        input["title"] = title;
    }
    if (input.contains("description") && (!input["description"].is_string() ||
        input["description"].get_ref<const std::string&>().size() > 2000))
        throw ApiError(400, "description must be a string of at most 2000 UTF-8 bytes");
    if (input.contains("completed") && !input["completed"].is_boolean())
        throw ApiError(400, "completed must be a boolean");
    return input;
}

int main(int argc, char** argv) {
    try {
        int port = 8080;
        std::string db_path = "tasks.db";
        for (int i = 1; i < argc; ++i) {
            const std::string arg = argv[i];
            if (arg == "--help") {
                std::cout << "Usage: taskflow [--port 1-65535] [--db PATH]\n";
                return 0;
            }
            if ((arg != "--port" && arg != "--db") || i + 1 == argc)
                throw std::runtime_error("Usage: taskflow [--port 1-65535] [--db PATH]");
            const std::string value = argv[++i];
            if (arg == "--port") port = static_cast<int>(number(value, 1, 65535));
            else if (value.empty()) throw std::runtime_error("Database path cannot be empty");
            else db_path = value;
        }

        Database database(db_path);
        httplib::Server server;
        server.new_task_queue = [] { return new httplib::ThreadPool(4); };
        server.set_payload_max_length(16 * 1024);
        server.set_read_timeout(5, 0);
        server.set_write_timeout(5, 0);
        server.set_default_headers({{"X-Content-Type-Options", "nosniff"}, {"Cache-Control", "no-store"}});
        server.set_exception_handler([](const auto&, auto& response, std::exception_ptr exception) {
            try { std::rethrow_exception(exception); }
            catch (const ApiError& error) { respond(response, {{"error", error.what()}}, error.status); }
            catch (const std::exception& error) {
                std::cerr << "Request failed: " << error.what() << '\n';
                respond(response, {{"error", "Internal server error"}}, 500);
            } catch (...) { respond(response, {{"error", "Internal server error"}}, 500); }
        });
        server.set_error_handler([](const auto&, auto& response) {
            if (response.body.empty())
                respond(response, {{"error", response.status == 404 ? "Route not found" :
                                           httplib::status_message(response.status)}}, response.status);
        });
        const auto id = [](const httplib::Request& request) {
            return number(request.matches[1].str(), 1, std::numeric_limits<std::int64_t>::max());
        };

        server.Get("/", [](const auto&, auto& response) {
            respond(response, {{"name", "TaskFlow C++ API"}, {"version", "1.0.0"},
                               {"endpoints", {"GET /health", "GET /api/tasks", "POST /api/tasks",
                                              "GET /api/tasks/{id}", "PATCH /api/tasks/{id}",
                                              "DELETE /api/tasks/{id}"}}});
        });
        server.Get("/health", [](const auto&, auto& response) {
            respond(response, {{"status", "ok"}});
        });
        server.Get("/api/tasks", [&](const auto& request, auto& response) {
            for (const auto& parameter : request.params) {
                if ((parameter.first != "completed" && parameter.first != "limit" &&
                     parameter.first != "offset") || request.params.count(parameter.first) != 1)
                    throw ApiError(400, "Unknown or repeated query parameter: " + parameter.first);
            }
            std::optional<bool> completed;
            if (request.has_param("completed")) {
                const auto value = request.get_param_value("completed");
                if (value != "true" && value != "false")
                    throw ApiError(400, "completed filter must be true or false");
                completed = value == "true";
            }
            const int limit = request.has_param("limit") ?
                static_cast<int>(number(request.get_param_value("limit"), 1, 100)) : 20;
            const int offset = request.has_param("offset") ?
                static_cast<int>(number(request.get_param_value("offset"), 0,
                                        std::numeric_limits<int>::max())) : 0;
            respond(response, database.list(completed, limit, offset));
        });
        server.Post("/api/tasks", [&](const auto& request, auto& response) {
            auto task = database.create(input_body(request));
            response.set_header("Location", "/api/tasks/" + std::to_string(task["id"].template get<std::int64_t>()));
            respond(response, task, 201);
        });
        server.Get(R"(/api/tasks/([1-9][0-9]*))", [&](const auto& request, auto& response) {
            auto task = database.find(id(request));
            if (!task) throw ApiError(404, "Task not found");
            respond(response, *task);
        });
        server.Patch(R"(/api/tasks/([1-9][0-9]*))", [&](const auto& request, auto& response) {
            const auto task_id = id(request);
            auto input = input_body(request, true);
            auto task = database.update(task_id, input);
            if (!task) throw ApiError(404, "Task not found");
            respond(response, *task);
        });
        server.Delete(R"(/api/tasks/([1-9][0-9]*))", [&](const auto& request, auto& response) {
            if (!database.remove(id(request))) throw ApiError(404, "Task not found");
            response.status = 204;
        });
        // A local learning project: keep the listener off public interfaces.
        std::cout << "TaskFlow listening on http://127.0.0.1:" << port << '\n' << std::flush;
        if (!server.listen("127.0.0.1", port)) throw std::runtime_error("Cannot bind port " + std::to_string(port));
    } catch (const std::exception& error) {
        std::cerr << "Startup failed: " << error.what() << '\n';
        return 1;
    }
}
