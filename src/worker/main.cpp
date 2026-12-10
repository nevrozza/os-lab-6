#include "worker.h"
#include <csignal>
#include <cstdio>
#include <iostream>
#include <new>
#include <exception>
#include <sys/prctl.h>
#include <unistd.h>

int main(int argc, char** argv) {
    try {
        int parent;
        if (argc != 4 || !parse_int(argv[3], parent) || parent <= 0) {
            std::cerr << "worker is started by controller\n";
            return 1;
        }
        // Родитель по ОС - controller, а не сосед по BST.
        // PR_SET_PDEATHSIG - посылаем SIGTERM при завершении родителя.
        if (prctl(PR_SET_PDEATHSIG, SIGTERM) == -1) {
            perror("prctl");
            return 1;
        }
        if (getppid() != parent) return 1;
        Mailbox box(argv[1], argv[2]);
        run_worker(box, argv[2]);
    } catch (const std::bad_alloc&) {
        std::cerr << "worker: out of memory\n";
        return 1;
    } catch (const std::exception& error) {
        std::cerr << "worker: " << error.what() << '\n';
        return 1;
    }
}
