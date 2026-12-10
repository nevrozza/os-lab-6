#include "controller.h"
#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <climits>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <iostream>
#include <stdexcept>
#include <sys/wait.h>
#include <unistd.h>

TempDirectory::TempDirectory() {
    // mkdtemp заменяет XXXXXX уникальным суффиксом и создаёт каталог
    char name[] = "/tmp/oslab6-XXXXXX";
    if (!mkdtemp(name)) {
        perror("mkdtemp");
        throw std::runtime_error("Cannot create IPC directory");
    }
    try {
        path = name;
    } catch (...) {
        if (rmdir(name) == -1) perror("rmdir");
        throw;
    }
}
TempDirectory::~TempDirectory() {
    // Удаляем файлы сокетов без выделения памяти, в том числе при bad_alloc.
    DIR* dir = opendir(path.c_str());
    if (!dir) {
        perror("opendir IPC directory");
    } else {
        const int fd = dirfd(dir);
        if (fd == -1) {
            perror("dirfd");
        } else {
            while (true) {
                errno = 0;
                dirent* entry = readdir(dir);
                if (!entry) {
                    if (errno) perror("readdir");
                    break;
                }
                if (std::strcmp(entry->d_name, ".") == 0 ||
                    std::strcmp(entry->d_name, "..") == 0) continue;
                // 0 - удаляем файл, а не каталог
                if (unlinkat(fd, entry->d_name, 0) == -1 && errno != ENOENT)
                    perror("unlinkat IPC endpoint");
            }
        }
        if (closedir(dir) == -1) perror("closedir");
    }
    if (rmdir(path.c_str()) == -1 && errno != ENOENT) perror("rmdir IPC directory");
}
Controller::Controller() {
    // /proc/self/exe - ссылка на исполняемый файл текущего процесса
    char path[PATH_MAX];
    const auto length = readlink("/proc/self/exe", path, sizeof(path) - 1);
    if (length == -1) {
        perror("readlink");
        throw std::runtime_error("Cannot locate controller executable");
    }
    if (length == static_cast<ssize_t>(sizeof(path) - 1))
        throw std::runtime_error("Executable path too long");
    path[length] = '\0';
    worker = path;
    // Заменяем имя исполняемого файла на worker
    worker.replace(worker.find_last_of('/') + 1, std::string::npos, "worker");
}
Controller::~Controller() {
    // Все worker являются дочерними процессами controller, даже если недоступны по BST.
    for (auto& entry : nodes) {
        pid_t pid = entry.second.pid;
        if (pid > 0 && kill(pid, SIGKILL) == -1 && errno != ESRCH) perror("kill");
    }
    for (auto& entry : nodes) {
        pid_t pid = entry.second.pid;
        if (pid <= 0) continue;
        int status;
        pid_t result;
        do { result = waitpid(pid, &status, 0); } while (result == -1 && errno == EINTR);
        if (result == -1 && errno != ECHILD) perror("waitpid");
    }
}
void Controller::output(const std::string& message) {
    std::cout << message << std::endl;
    if (!std::cout) throw std::runtime_error("controller output failed");
}
void Controller::reap() {
    while (true) {
        int status;
        // -1 - любой ребёнок, WNOHANG - не блокируемся
        pid_t pid = waitpid(-1, &status, WNOHANG);
        if (pid == 0) return;
        if (pid == -1) {
            if (errno == EINTR) continue;
            if (errno == ECHILD) return;
            perror("waitpid");
            throw std::runtime_error("Cannot reap worker");
        }
        for (auto& entry : nodes) {
            if (entry.second.pid == pid) {
                entry.second.pid = -1;
                box.drop(entry.second.token);
                break;
            }
        }
    }
}
void Controller::pump(long timeout) {
    // Сокет ZeroMQ, обычный fd не нужен, ждём входящие сообщения
    zmq_pollitem_t item{box.socket(), 0, ZMQ_POLLIN, 0};
    if (zmq_poll(&item, 1, timeout) == -1 && zmq_errno() != EINTR)
        throw std::runtime_error("controller zmq_poll failed");
    maintain();
}
void Controller::run() {
    while (!exiting && !interrupted) {
        // Первый элемент - сокет ZeroMQ, второй - обычный дескриптор stdin
        zmq_pollitem_t items[] = {
            {box.socket(), 0, ZMQ_POLLIN, 0},
            {nullptr, STDIN_FILENO, ZMQ_POLLIN, 0}
        };
        long timeout = POLL_INTERVAL;
        if (heartbeat > 0) timeout = static_cast<long>(std::min<Millis>(heartbeat, POLL_INTERVAL));
        if (zmq_poll(items, 2, timeout) == -1) {
            if (zmq_errno() == EINTR) continue;
            throw std::runtime_error("controller zmq_poll failed");
        }
        maintain();
        if (items[1].revents & (ZMQ_POLLIN | ZMQ_POLLERR)) {
            // Выбранный размер порции чтения, не ограничивает общую длину команды
            char buffer[8192];
            const ssize_t count = read(STDIN_FILENO, buffer, sizeof(buffer));
            if (count > 0) feed(buffer, static_cast<std::size_t>(count));
            else if (count == 0) {
                if (!token.empty() || !header.empty() || invalid_line) finish_line();
                exiting = true;
            } else if (errno != EINTR && errno != EAGAIN) {
                perror("read stdin");
                throw std::runtime_error("input failed");
            }
        }
    }
    if (!interrupted) drain();
}
