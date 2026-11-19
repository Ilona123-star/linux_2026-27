#include <iostream>
#include <fstream>
#include <string>
#include <map>
#include <filesystem>
#include <ctime>
#include <cstdlib>
#include <cerrno>

#include <unistd.h>
#include <fcntl.h>
#include <sys/inotify.h>
#include <sys/stat.h>

namespace fs = std::filesystem;

const std::string WATCH_DIR = "/tmp/very_corrupted_files";
const std::string LOG_FILE = "/tmp/very_corrupted_files_watch.txt";

std::map<int, std::string> watches;

void daemonize() {
    pid_t pid = fork();

    if (pid < 0) exit(EXIT_FAILURE);
    if (pid > 0) exit(EXIT_SUCCESS);

    if (setsid() < 0) exit(EXIT_FAILURE);

    pid = fork();

    if (pid < 0) exit(EXIT_FAILURE);
    if (pid > 0) exit(EXIT_SUCCESS);

    umask(0);
    chdir("/");

    close(STDIN_FILENO);
    close(STDOUT_FILENO);
    close(STDERR_FILENO);

    open("/dev/null", O_RDONLY);
    open("/dev/null", O_WRONLY);
    open("/dev/null", O_WRONLY);
}

void log_event(const std::string& operation,
               const std::string& path) {
    std::ofstream log(LOG_FILE, std::ios::app);

    if (!log) return;

    std::time_t now = std::time(nullptr);
    char timestamp[20];

    std::tm local_time{};
    localtime_r(&now, &local_time);

    std::strftime(timestamp, sizeof(timestamp),
                  "%Y-%m-%d %H:%M:%S", &local_time);

    log << "[" << timestamp << "] "
        << operation << " " << path << std::endl;
}

int add_watch(int fd, const fs::path& directory,
              const std::string& relative_path) {
    uint32_t mask =
        IN_CREATE | IN_MODIFY | IN_ACCESS |
        IN_ATTRIB | IN_DELETE | IN_MOVED_FROM |
        IN_MOVED_TO | IN_DELETE_SELF | IN_MOVE_SELF;

    int wd = inotify_add_watch(fd, directory.c_str(), mask);

    if (wd >= 0) {
        watches[wd] = relative_path;
    }

    return wd;
}

void add_watch_tree(int fd, const fs::path& directory,
                    const std::string& relative_path) {
    add_watch(fd, directory, relative_path);

    std::error_code error;

    fs::recursive_directory_iterator it(
        directory, fs::directory_options::skip_permission_denied,
        error
    );

    fs::recursive_directory_iterator end;

    while (!error && it != end) {
        if (it->is_directory(error)) {
            fs::path relative =
                fs::relative(it->path(), directory, error);

            if (!error) {
                std::string path = relative_path;

                if (!path.empty()) path += "/";

                path += relative.string();

                add_watch(fd, it->path(), path);
            }
        }

        it.increment(error);
    }
}

int main() {
    std::error_code error;

    fs::create_directories(WATCH_DIR, error);

    daemonize();

    int fd = inotify_init1(IN_CLOEXEC);

    if (fd < 0) return 1;

    add_watch_tree(fd, WATCH_DIR, "");

    char buffer[16384]
        __attribute__((aligned(__alignof__(struct inotify_event))));

    while (true) {
        ssize_t length = read(fd, buffer, sizeof(buffer));

        if (length < 0) {
            if (errno == EINTR) continue;
            break;
        }

        for (char* ptr = buffer;
             ptr < buffer + length;) {

            auto* event =
                reinterpret_cast<struct inotify_event*>(ptr);

            if (event->mask & IN_IGNORED) {
                watches.erase(event->wd);
                ptr += sizeof(struct inotify_event) + event->len;
                continue;
            }

            std::string base = watches[event->wd];
            std::string path = base;

            if (event->len > 0 && event->name[0] != '\0') {
                if (!path.empty()) path += "/";
                path += event->name;
            }

            bool is_directory = event->mask & IN_ISDIR;

            if (is_directory && !path.empty()) {
                path += "/";
            }

            if (event->mask & IN_CREATE) {
                log_event("CREATE", path);

                if (is_directory) {
                    std::string relative = path;

                    if (!relative.empty()) relative.pop_back();
add_watch_tree(
                        fd,
                        fs::path(WATCH_DIR) / relative,
                        relative
                    );
                }
            }

            if (event->mask & IN_MODIFY)
                log_event("MODIFY", path);

            if (event->mask & IN_ACCESS)
                log_event("ACCESS", path);

            if (event->mask & IN_ATTRIB)
                log_event("ATTRIB", path);

            if (event->mask & IN_MOVED_FROM)
                log_event("MOVED_FROM", path);

            if (event->mask & IN_MOVED_TO) {
                log_event("MOVED_TO", path);

                if (is_directory) {
                    std::string relative = path;
                    if (!relative.empty()) relative.pop_back();

                    add_watch_tree(
                        fd,
                        fs::path(WATCH_DIR) / relative,
                        relative
                    );
                }
            }

            if (event->mask & IN_DELETE)
                log_event("DELETE", path);

            if (event->mask & IN_DELETE_SELF)
                log_event("DELETE", path);

            ptr += sizeof(struct inotify_event) + event->len;
        }
    }

    close(fd);
    return 0;
}
