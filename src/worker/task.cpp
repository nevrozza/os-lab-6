#include "worker.h"
#include <iostream>
#include <limits>
#include <sstream>

namespace {
void reply(Mailbox& box, const Route& route, std::int64_t serial, const std::string& result);
}

void report_relay_failure(Mailbox& box, const Packet& packet) {
    std::istringstream input(packet.body);
    input.exceptions(std::ios::badbit);
    char op;
    std::int64_t serial;
    if (input >> op >> serial && (op == 'B' || op == 'D' || op == 'E'))
        reply(box, packet.back, serial, "error Node is unavailable");
}
void handle_data(Mailbox& box, Task& task, const Packet& packet) {
    std::istringstream input(packet.body);
    input.exceptions(std::ios::badbit);
    char op;
    if (!(input >> op)) return;
    if (op == 'B') {
        task = Task{};
        if (input >> task.serial >> task.expected) {
            task.reply = packet.back;
            task.valid = task.expected >= 1 && task.expected <= MAX_NUMBERS;
        }
    } else if (op == 'D') {
        std::int64_t serial;
        // Номер запроса не позволяет старым пакетам попасть в новое вычисление
        if (!(input >> serial) || serial != task.serial || !task.valid) return;
        std::int64_t value;
        while (input >> value) {
            ++task.received;
            if (task.received > task.expected) {
                task.valid = false;
                break;
            }
            task.sum += value;
        }
        if (!input.eof()) task.valid = false;
        // Следующее подтверждение содержит общий счётчик и заменит потерянное.
        if (task.valid) box.send(task.reply, "G " + std::to_string(serial) +
                                 " " + std::to_string(task.received));
    } else if (op == 'X') {
        std::int64_t serial;
        if (input >> serial && serial == task.serial) task = Task{};
    } else if (op == 'E') {
        std::int64_t serial;
        if (!(input >> serial) || serial != task.serial) return;
        std::string result;
        if (!task.valid || task.received != task.expected)
            result = "error Incomplete request";
        // Суммируем в __int128, но результат должен помещаться в int64_t
        else if (task.sum < std::numeric_limits<std::int64_t>::min() ||
                 task.sum > std::numeric_limits<std::int64_t>::max())
            result = "error Sum overflow";
        else
            result = "ok " + std::to_string(static_cast<std::int64_t>(task.sum));
        reply(box, task.reply, serial, result);
        task = Task{};
    }
}

namespace {
void reply(Mailbox& box, const Route& route, std::int64_t serial, const std::string& result) {
    if (!box.send(route, "R " + std::to_string(serial) + " " + result))
        std::cerr << "worker: result queue full; controller will detect timeout\n";
}
}
