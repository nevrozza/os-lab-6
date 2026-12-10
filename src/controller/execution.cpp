#include "controller.h"

bool Controller::send_data(const std::string& message) {
    auto& e = execution;
    const Millis deadline = now_ms() + IDLE_TIMEOUT;
    while (!interrupted && e.error.empty() && live_path(e.id)) {
        if (box.send(e.route, message, Channel::Data)) return true;
        if (now_ms() >= deadline) break;
        pump(DATA_POLL_INTERVAL);
    }
    return false;
}
void Controller::begin_exec() {
    auto& e = execution;
    e.active = true;
    e.has_id = parse_int(header[1], e.id);
    if (!e.has_id || !parse_i64(header[2], e.expected) ||
        e.expected < 1 || e.expected > MAX_NUMBERS || invalid_line) {
        e.error = "Invalid arguments"; return;
    }
    if (!tree.contains(e.id)) { e.error = "Not found"; return; }
    if (!live_path(e.id)) { e.error = "Node is unavailable"; return; }
    e.serial = ++sequence;
    e.route = route_to(e.id);
    e.last_progress = now_ms();
    e.started = send_data("B " + std::to_string(e.serial) + " " +
                          std::to_string(e.expected));
    if (!e.started && e.error.empty()) e.error = "Node is unavailable";
}
void Controller::flush_batch() {
    auto& e = execution;
    if (e.batch_count == 0 || !e.error.empty()) return;
    // Ограничиваем число неподтверждённых порций до самого worker.
    // Пока ждём, продолжаем обрабатывать heartbeat и другие ответы.
    constexpr auto window = static_cast<std::int64_t>(BATCH_SIZE) * WINDOW_BATCHES;
    e.last_progress = now_ms();
    while (!interrupted && e.error.empty() && live_path(e.id) &&
           e.seen - e.batch_count - e.acknowledged >= window) {
        if (now_ms() - e.last_progress >= IDLE_TIMEOUT) break;
        pump(DATA_POLL_INTERVAL);
    }
    if (interrupted || !live_path(e.id) || e.seen - e.batch_count - e.acknowledged >= window ||
        !send_data("D " + std::to_string(e.serial) + e.batch)) {
        if (e.error.empty()) e.error = "Node is unavailable";
    }
    e.batch.clear();
    e.batch_count = 0;
    maintain();
}
void Controller::accept_number(const std::string& number) {
    auto& e = execution;
    if (!e.error.empty()) return;
    std::int64_t value;
    if (!parse_i64(number, value) || e.seen >= e.expected || invalid_line) {
        e.error = "Invalid arguments"; return;
    }
    ++e.seen;
    e.batch += ' ';
    e.batch += std::to_string(value);
    if (++e.batch_count >= BATCH_SIZE) flush_batch();
}
void Controller::finish_exec() {
    auto& e = execution;
    if (e.error.empty() && (invalid_line || e.seen != e.expected))
        e.error = "Invalid arguments";
    flush_batch();
    if (e.error.empty()) {
        if (send_data("E " + std::to_string(e.serial)))
            pending.emplace(e.serial, Pending{e.id, now_ms() + IDLE_TIMEOUT});
        else if (e.error.empty()) e.error = "Node is unavailable";
    }
    if (!e.error.empty()) {
        // Если отмена не дошла, следующее B всё равно заменит старую задачу.
        if (e.started) box.send(e.route, "X " + std::to_string(e.serial), Channel::Data);
        std::string prefix = "Error: ";
        if (e.has_id) prefix = "Error:" + std::to_string(e.id) + ": ";
        output(prefix + e.error);
    }
}
