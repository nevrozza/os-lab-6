#include "controller.h"
#include <sstream>

namespace {
constexpr Millis confirm_retry = 250; // мс, повтор при отсутствии подтверждения
constexpr Millis queue_retry = 50; // мс, повтор при заполненной очереди
constexpr int receive_limit = 256; // Максимум сообщений за проход, чтобы не задерживать ввод
}

void Controller::receive() {
    for (int i = 0; i < receive_limit; ++i) {
        auto packet = box.receive();
        if (!packet) break;
        if (!packet->remaining.empty()) continue;
        std::istringstream input(packet->body);
        input.exceptions(std::ios::badbit);
        char op;
        if (!(input >> op)) continue;
        if (op == 'H' || op == 'K') {
            receive_heartbeat(input, op);
        } else if (op == 'A') {
            std::int64_t serial;
            if (input >> serial && serial == probe_serial) probe_answer = true;
        } else if (op == 'G') {
            receive_progress(input);
        } else if (op == 'R') {
            receive_result(input);
        }
    }
}

void Controller::maintain() {
    reap();
    receive();
    const Millis time = now_ms();
    for (auto it = pending.begin(); it != pending.end();) {
        if (!live_path(it->second.id) || time >= it->second.deadline) {
            output("Error:" + std::to_string(it->second.id) + ": Node is unavailable");
            it = pending.erase(it);
        } else ++it;
    }
    for (auto& entry : nodes) {
        auto& node = entry.second;
        if (!node.configured && time >= node.next_config && live_path(entry.first))
            configure(entry.first);
        if (heartbeat > 0 && !node.reported &&
            time - node.last_beat >= HEARTBIT_MISSES * heartbeat) {
            output("Heartbit: node " + std::to_string(entry.first) + " is unavailable now");
            node.reported = true;
        }
    }
}
bool Controller::probe(int id) {
    maintain();
    if (!live_path(id)) return false;
    probe_serial = ++sequence;
    probe_answer = false;
    const Route path = route_to(id);
    const std::string message = "P " + std::to_string(probe_serial);
    const Millis deadline = now_ms() + PROBE_TIMEOUT;
    Millis next_send = 0;
    while (!interrupted && now_ms() < deadline && live_path(id)) {
        if (now_ms() >= next_send) {
            // Если очередь заполнена, повторяем раньше, чем при ожидании подтверждения.
            if (box.send(path, message)) next_send = now_ms() + confirm_retry;
            else next_send = now_ms() + queue_retry;
        }
        pump(POLL_INTERVAL);
        if (probe_answer) return true;
    }
    return false;
}
void Controller::drain() {
    while (!pending.empty() && !interrupted) pump(POLL_INTERVAL);
}
void Controller::configure(int id) {
    auto& node = nodes.at(id);
    const Route path = route_to(id);
    const std::string message = "C " + std::to_string(node.config_serial) + " " +
        std::to_string(heartbeat) + " " + encode_route(neighbors(id));
    // Постановка в очередь не подтверждает настройку. Для этого ждём K.
    if (box.send(path, message)) node.next_config = now_ms() + confirm_retry;
    else node.next_config = now_ms() + queue_retry;
}
bool Controller::configure_nodes(const std::vector<int>& ids) {
    const auto serial = ++sequence;
    const Millis time = now_ms();
    for (int id : ids) {
        auto& node = nodes.at(id);
        node.config_serial = serial;
        node.configured = false;
        node.next_config = 0;
        // Начинаем отсчёт заново только для перенастраиваемых узлов.
        node.last_beat = time;
    }
    const Millis deadline = now_ms() + PROBE_TIMEOUT;
    bool complete = false;
    while (!interrupted && now_ms() < deadline) {
        maintain();
        complete = true;
        for (int id : ids) {
            if (live_path(id) && !nodes.at(id).configured) complete = false;
        }
        if (complete) break;
        pump(POLL_INTERVAL);
    }
    // maintain продолжит попытки настройки неподтвердивших живых узлов.
    return complete;
}
void Controller::heartbit(Millis interval) {
    heartbeat = interval;
    std::vector<int> ids;
    for (auto& entry : nodes) {
        entry.second.reported = false;
        ids.push_back(entry.first);
    }
    if (configure_nodes(ids)) output("Ok");
    else output("Error: Heartbit configuration not confirmed");
}
void Controller::ping(int id) {
    if (!tree.contains(id)) { output("Error: Not found"); return; }
    if (probe(id)) output("Ok: 1");
    else output("Ok: 0");
}

void Controller::receive_heartbeat(std::istream& input, char op) {
    std::string from;
    std::int64_t serial;
    Millis sent = 0;
    if (!(input >> serial >> from)) return;
    if (op == 'H' && !(input >> sent)) return;
    for (auto& entry : nodes) {
        auto& node = entry.second;
        if (node.token != from || node.config_serial != serial ||
            !live_path(entry.first)) continue;
        if (op == 'K') {
            if (!node.configured) {
                node.last_beat = now_ms();
                node.reported = false;
            }
            node.configured = true;
        } else {
            // Устаревший heartbeat не должен снова помечать узел живым.
            const Millis time = now_ms();
            if (sent > time || sent <= node.last_beat) return;
            node.last_beat = sent;
            if (heartbeat > 0 && time - sent < HEARTBIT_MISSES * heartbeat)
                node.reported = false;
        }
        return;
    }
}

void Controller::receive_progress(std::istream& input) {
    std::int64_t serial, count;
    if (!(input >> serial >> count)) return;
    auto& e = execution;
    if (e.active && serial == e.serial && count > e.acknowledged && count <= e.seen) {
        e.acknowledged = count;
        e.last_progress = now_ms();
    }
    auto it = pending.find(serial);
    if (it != pending.end()) it->second.deadline = now_ms() + IDLE_TIMEOUT;
}

void Controller::receive_result(std::istream& input) {
    std::int64_t serial;
    std::string status, result;
    if (!(input >> serial >> status)) return;
    std::getline(input, result);
    if (!result.empty() && result.front() == ' ') result.erase(0, 1);
    auto it = pending.find(serial);
    if (it != pending.end()) {
        std::string prefix = "Error:";
        if (status == "ok") prefix = "Ok:";
        output(prefix + std::to_string(it->second.id) + ": " + result);
        pending.erase(it);
    } else if (execution.active && serial == execution.serial && status != "ok" &&
               execution.error.empty()) {
        execution.error = result;
    }
}
