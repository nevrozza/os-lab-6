#include "controller.h"
#include <cerrno>
#include <cstdio>
#include <sys/wait.h>
#include <unistd.h>

Route Controller::route_to(int id) const {
    Route result;
    for (int hop : tree.path(id)) result.push_back(nodes.at(hop).token);
    return result;
}
Route Controller::neighbors(int id) const {
    Route result;
    const auto parent_path = tree.path(id);
    if (parent_path.size() > 1) result.push_back(nodes.at(parent_path[parent_path.size() - 2]).token);
    else result.push_back("c");
    for (const auto& entry : nodes) {
        auto path = tree.path(entry.first);
        if (path.size() > 1 && path[path.size() - 2] == id)
            result.push_back(entry.second.token);
    }
    return result;
}
bool Controller::live_path(int id) const {
    auto path = tree.path(id);
    if (path.empty()) return false;
    for (int hop : path)
        if (nodes.at(hop).pid <= 0) return false;
    return true;
}
pid_t Controller::spawn(const std::string& name) {
    // У ZeroMQ есть внутренние потоки; между fork и exec вызываем только безопасные функции.
    const std::string parent = std::to_string(getpid());
    const char* program = worker.c_str();
    const char* dir = directory.path.c_str();
    const char* identity = name.c_str();
    const char* parent_id = parent.c_str();
    pid_t pid = fork();
    if (pid == 0) {
        execl(program, program, dir, identity, parent_id, static_cast<char*>(nullptr));
        const char message[] = "exec worker failed\n";
        (void)write(STDERR_FILENO, message, sizeof(message) - 1);
        _exit(1);
    }
    if (pid == -1) perror("fork");
    return pid;
}
bool Controller::stop_node(int id) {
    auto& node = nodes.at(id);
    if (node.pid <= 0) return true;
    if (kill(node.pid, SIGTERM) == -1 && errno != ESRCH) {
        perror("kill SIGTERM");
        return false;
    }
    // Даём процессу 2 секунды на завершение по SIGTERM, затем используем SIGKILL
    const Millis deadline = now_ms() + 2000;
    while (node.pid > 0 && now_ms() < deadline) pump(POLL_INTERVAL);
    if (node.pid > 0) {
        if (kill(node.pid, SIGKILL) == -1 && errno != ESRCH) {
            perror("kill SIGKILL");
            return false;
        }
        int status;
        pid_t result;
        // 0 - ждём завершения конкретного ребёнка и забираем статус
        do { result = waitpid(node.pid, &status, 0); } while (result == -1 && errno == EINTR);
        if (result == -1 && errno != ECHILD) {
            perror("waitpid");
            return false;
        }
        node.pid = -1;
    }
    return true;
}
void Controller::forget(int id, bool predecessor) {
    const std::string name = nodes.at(id).token;
    tree.erase(id, predecessor);
    nodes.erase(id);
    box.drop(name);
    // Удаляем файлы обоих каналов, управляющего и данных
    for (const auto& suffix : {"", "-d"}) {
        if (unlink((directory.path + "/" + name + suffix).c_str()) == -1 && errno != ENOENT)
            perror("unlink worker endpoint");
    }
}
void Controller::create(int id, std::optional<int> hint) {
    if (tree.contains(id)) { output("Error: Already exists"); return; }
    auto parent = tree.parent_for(id);
    // Для корня пустого дерева допускаем явное указание -1.
    if (hint && (parent || *hint != -1)) {
        if (!tree.contains(*hint)) {
            output("Error: Parent not found"); return;
        } else if (parent != hint) {
            output("Error: Invalid parent for BST"); return;
        }
    }
    if (parent && !probe(*parent)) {
        output("Error: Parent is unavailable"); return;
    }
    const std::string name = "n" + std::to_string(++sequence);
    nodes.emplace(id, Node{name, -1, now_ms()});
    try {
        tree.insert(id);
    } catch (...) {
        nodes.erase(id);
        throw;
    }
    nodes.at(id).pid = spawn(name);
    if (nodes.at(id).pid == -1) {
        forget(id);
        output("Error: Cannot create process");
        return;
    }
    std::vector<int> configure_ids{id};
    if (parent) configure_ids.push_back(*parent);
    if (!probe(id) || !configure_nodes(configure_ids) || !live_path(id)) {
        if (stop_node(id)) forget(id);
        output("Error: Worker did not start");
        return;
    }
    output("Ok: " + std::to_string(nodes.at(id).pid));
}
void Controller::remove(int id) {
    if (!tree.contains(id)) { output("Error: Not found"); return; }
    drain();
    if (!probe(id)) { output("Error: Node is unavailable"); return; }
    bool predecessor = false;
    auto replacement = tree.replacement_for(id);
    if (replacement && !probe(*replacement)) {
        replacement = tree.replacement_for(id, true);
        if (!replacement || !probe(*replacement)) {
            output("Error: Replacement node is unavailable");
            return;
        }
        predecessor = true;
    }
    if (!stop_node(id)) { output("Error: Cannot terminate process"); return; }
    forget(id, predecessor);
    std::vector<int> ids;
    Route root;
    for (const auto& entry : nodes) {
        ids.push_back(entry.first);
        auto path = route_to(entry.first);
        if (!path.empty() && root.empty()) root.push_back(path.front());
    }
    box.retain(root);
    const bool confirmed = configure_nodes(ids);
    if (confirmed) output("Ok");
    else output("Error: Node removed but new routes not confirmed by all live nodes");
}
