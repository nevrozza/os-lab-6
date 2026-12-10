#include "controller.h"
#include <cstdio>
#include <iostream>
#include <new>
#include <exception>

volatile sig_atomic_t interrupted = 0;
namespace {
void on_signal(int);
}

int main() {
    struct sigaction action{};
    action.sa_handler = on_signal;
    if (sigemptyset(&action.sa_mask) == -1 ||
        sigaction(SIGINT, &action, nullptr) == -1 ||
        sigaction(SIGTERM, &action, nullptr) == -1) {
        perror("sigaction");
        return 1;
    }
    // Если читатель закроет stdout, обрабатываем ошибку записи вместо SIGPIPE,
    // чтобы успеть завершить дочерние процессы.
    action.sa_handler = SIG_IGN;
    if (sigaction(SIGPIPE, &action, nullptr) == -1) {
        perror("sigaction SIGPIPE");
        return 1;
    }
    try {
        Controller controller;
        controller.run();
    } catch (const std::bad_alloc&) {
        std::cerr << "controller: out of memory\n";
        return 1;
    } catch (const std::exception& error) {
        std::cerr << "controller: " << error.what() << '\n';
        return 1;
    }
}

namespace {
void on_signal(int) { interrupted = 1; }
}
