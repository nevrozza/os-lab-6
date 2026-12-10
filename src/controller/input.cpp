#include "controller.h"
#include <cctype>

void Controller::command() {
    if (header.empty() && !invalid_line) return;
    if (invalid_line || header.empty()) { output("Error: Invalid arguments"); return; }
    const auto& op = header[0];
    int id = 0, parent = 0;
    if (op == "exit" && header.size() == 1) {
        exiting = true;
    } else if (op == "create" && (header.size() == 2 || header.size() == 3) &&
               parse_int(header[1], id) &&
               (header.size() == 2 || parse_int(header[2], parent))) {
        std::optional<int> hint;
        if (header.size() == 3) hint = parent;
        create(id, hint);
    } else if (op == "remove" && header.size() == 2 && parse_int(header[1], id)) {
        remove(id);
    } else if (op == "ping" && header.size() == 2 && parse_int(header[1], id)) {
        ping(id);
    } else if (op == "heartbit" && header.size() == 2 &&
               parse_int(header[1], id) && id > 0) {
        heartbit(id);
    } else if (op == "exec" && header.size() >= 2 && parse_int(header[1], id)) {
        output("Error:" + std::to_string(id) + ": Invalid arguments");
    } else {
        output("Error: Invalid arguments");
    }
}
void Controller::accept_token() {
    if (token.empty()) return;
    if (execution.active) {
        accept_number(token);
    // Храним не больше четырёх токенов: самой длинной обычной команде нужно три.
    // Четвёртый позволяет обнаружить лишний аргумент.
    } else if (header.size() < 4) {
        header.push_back(token);
        if (header.size() == 3 && header[0] == "exec") begin_exec();
    } else invalid_line = true;
    token.clear();
}
void Controller::finish_line() {
    accept_token();
    if (execution.active) finish_exec();
    else command();
    execution = ExecInput{};
    header.clear();
    invalid_line = false;
}
void Controller::feed(const char* data, std::size_t length) {
    for (std::size_t i = 0; i < length && !exiting && !interrupted; ++i) {
        const unsigned char ch = static_cast<unsigned char>(data[i]);
        if (ch == '\n') finish_line();
        else if (std::isspace(ch)) accept_token();
        // 128 - выбранный запас для одного токена; не предел длины exec
        else if (token.size() < 128) token += static_cast<char>(ch);
        else invalid_line = true;
    }
}
