#include <cerrno>
#include <cstdio>
#include <string>
#include <vector>

#include <cstdlib>
#include <cstring>

#include <arpa/inet.h>
#include <errno.h>
#include <linux/netlink.h>
#include <linux/rtnetlink.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

class netSend {
  private:
    static constexpr int NETWORK_PORT_MIN = 1;
    static constexpr int NETWORK_PORT_MAX = 65535;

    int af = AF_INET;
    int listen_fd = -1;
    int cl_fd = -1;
    std::vector<struct pollfd> fds;
    std::string ip = "0.0.0.0";
    in_port_t port = 0;
    struct sockaddr_storage addr = {};
    socklen_t sock_len = 0;
    bool listen_mode = false;
    bool udp_mode = false;

    void print_help(void) {
        fprintf(
            stdout,
            "ns [-4 enables ipv4 (default)] [-6 enables ipv6] [-l "
            "enables listener mode]\n"
            "    [-h prints help page] [-u uses UDP] [destination] [port]\n");
        fflush(stdout);
    }
    bool is_valid_4(char *arg) {
        struct in_addr addr;
        return arg && inet_pton(AF_INET, arg, &addr) == 1;
    }
    bool is_valid_6(char *arg) {
        struct in6_addr addr;
        return arg && inet_pton(AF_INET6, arg, &addr) == 1;
    }
    unsigned resolve_name(const char *hn) {
        struct addrinfo hints = {};
        struct addrinfo *res = NULL;

        hints.ai_family = af;
        hints.ai_socktype = SOCK_STREAM;

        int e = getaddrinfo(hn, NULL, &hints, &res);
        if (e) {
            fprintf(stderr, "couldn't resolve host: %s\n", gai_strerror(e));
            fflush(stderr);
            exit(1);
        }

        void *addr = NULL;
        char ipstr[INET6_ADDRSTRLEN];

        if (af == AF_INET) {
            struct sockaddr_in *v4 = (struct sockaddr_in *)res->ai_addr;
            addr = &(v4->sin_addr);
        } else {
            struct sockaddr_in6 *v6 = (struct sockaddr_in6 *)res->ai_addr;
            addr = &(v6->sin6_addr);
        }

        inet_ntop(res->ai_family, addr, ipstr, sizeof(ipstr));

        ip = ipstr;

        freeaddrinfo(res);
        return 0;
    }
    bool is_port(const char *str) {
        char *endptr;
        int pval = strtol(str, &endptr, 10);

        if (pval < NETWORK_PORT_MIN || pval > NETWORK_PORT_MAX ||
            *endptr != '\0' || errno == ERANGE)
            return false;

        return true;
    }
    void run_receiver(void) {
        listen_fd = socket(af, SOCK_STREAM, 0);
        if (listen_fd < 0) {
            perror("couldn't open socket");
            exit(EXIT_FAILURE);
        }
        fds.push_back({listen_fd, POLLIN, 0});
        fds.push_back({STDIN_FILENO, POLLIN, 0});

        if (bind(listen_fd, reinterpret_cast<struct sockaddr *>(&addr),
                 sock_len) < 0) {
            perror("couldn't bind port to the ip");
            close(listen_fd);
            exit(EXIT_FAILURE);
        }

        if (listen(listen_fd, 1) < 0) {
            perror("listening the descriptor failed");
            close(listen_fd);
            exit(EXIT_FAILURE);
        }

        while (1) {
            if (poll(fds.data(), fds.size(), -1) < 0) {
                perror("connection error");
                break;
            }

            if (fds[1].revents & (POLLIN | POLLHUP)) {
                char tmp[1024];
                if (read(STDIN_FILENO, tmp, sizeof(tmp)) <= 0)
                    break;
            }
            if (fds.at(0).revents & POLLIN) {
                if (int client_fd = accept(listen_fd, NULL, NULL);
                    client_fd >= 0)
                    fds.push_back({client_fd, POLLIN, 0});
                else
                    continue;
            }

            for (size_t i = 2; i < fds.size(); i++) {
                if (!(fds.at(i).revents & POLLIN))
                    continue;

                char buf[1024];
                ssize_t n = recv(fds.at(i).fd, buf, sizeof(buf), 0);
                if (n <= 0) {
                    close(fds.at(i).fd);
                    fds.erase(fds.begin() + i);
                    i--;
                    continue;
                }

                if (fwrite(buf, 1, n, stdout) != n) {
                    fwrite("error while writing full buffer\n", 1, 32, stderr);
                    fflush(stderr);
                }

                fflush(stdout);
            }
        }
    }
    void run_receiver_udp(void) {
        listen_fd = socket(af, SOCK_DGRAM, IPPROTO_UDP);
        if (listen_fd < 0) {
            perror("couldn't open socket");
            exit(EXIT_FAILURE);
        }
        fds.push_back({listen_fd, POLLIN, 0});
        fds.push_back({STDIN_FILENO, POLLIN, 0});

        if (bind(listen_fd, reinterpret_cast<struct sockaddr *>(&addr),
                 sock_len) < 0) {
            perror("couldn't bind port to the ip");
            close(listen_fd);
            exit(EXIT_FAILURE);
        }

        while (1) {
            if (poll(fds.data(), fds.size(), -1) < 0) {
                perror("connection error");
                break;
            }

            if (fds[1].revents & (POLLIN | POLLHUP)) {
                char tmp[1024];
                if (read(STDIN_FILENO, tmp, sizeof(tmp)) <= 0)
                    break;
            }
            if (fds.at(0).revents & POLLIN) {
                char buf[1024];
                ssize_t n = recv(fds.at(0).fd, buf, sizeof(buf), 0);
                if (n <= 0) {
                    close(fds.at(0).fd);
                    continue;
                }

                if (fwrite(buf, 1, n, stdout) != n) {
                    fwrite("error while writing full buffer\n", 1, 32, stderr);
                    fflush(stderr);
                }

                fflush(stdout);
            }
        }
    }
    void run_client(void) {
        cl_fd = socket(af, SOCK_STREAM, 0);
        if (cl_fd < 0) {
            perror("couldn't create socket");
            return;
        }

        if (connect(cl_fd, reinterpret_cast<struct sockaddr *>(&addr),
                    sock_len) < 0) {
            perror("couldn't connect");
            return;
        }

        char buf[1024];
        ssize_t len = 0;

        while ((len = read(STDIN_FILENO, buf, sizeof(buf))) != 0) {
            if (len < 0) {
                if (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK) {
                    continue;
                }
                perror("read failed");
                return;
            }

            if (send(cl_fd, buf, static_cast<size_t>(len), 0) != len) {
                perror("error while sending");
                return;
            }
        }
    }
    void run_client_udp(void) {
        cl_fd = socket(af, SOCK_DGRAM, IPPROTO_UDP);
        if (cl_fd < 0) {
            perror("couldn't create socket");
            return;
        }

        if (connect(cl_fd, reinterpret_cast<struct sockaddr *>(&addr),
                    sock_len) < 0) {
            perror("couldn't connect");
            return;
        }

        char buf[1024];
        ssize_t len = 0;

        while ((len = read(STDIN_FILENO, buf, sizeof(buf))) != 0) {
            if (len < 0) {
                if (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK) {
                    continue;
                }
                perror("read failed");
                return;
            }

            if (send(cl_fd, buf, static_cast<size_t>(len), 0) != len) {
                perror("error while sending");
                return;
            }
        }
    }
    void setup(int argc, char **argv) {
        for (size_t i = 1; i < argc; i++) {
            if (!strcmp(argv[i], "-h")) {
                print_help();
                return;
            } else if (!strcmp(argv[i], "-4")) {
                af = AF_INET;
                ip = "0.0.0.0";
            } else if (!strcmp(argv[i], "-6")) {
                af = AF_INET6;
                ip = "::";
            } else if (is_valid_4(argv[i]) || is_valid_6(argv[i]))
                ip = argv[i];
            else if (!strcmp(argv[i], "-l"))
                listen_mode = true;
            else if (!strcmp(argv[i], "-u"))
                udp_mode = true;
            else if (is_port(argv[i])) {
                int pval = atoi(argv[i]);
                port = htons(pval);
            } else if (!resolve_name(argv[i])) {
            } else
                return;
        }

        if (!port) {
            fprintf(stderr, "ns: missing port number\n");
            fflush(stderr);
            exit(1);
        }

        if (af == AF_INET6) {
            auto i6 = ((struct sockaddr_in6 *)&addr);
            i6->sin6_port = port;
            i6->sin6_family = af;
            sock_len = sizeof(*i6);
        } else {
            auto i4 = ((struct sockaddr_in *)&addr);
            i4->sin_port = port;
            i4->sin_family = af;
            sock_len = sizeof(*i4);
        }

        if (af == AF_INET6)
            if (inet_pton(af, ip.c_str(),
                          &reinterpret_cast<struct sockaddr_in6 *>(&addr)
                               ->sin6_addr) != 1) {
                fprintf(stderr, "invalid ip address\n");
                fflush(stderr);
                exit(1);
            }
        if (af == AF_INET)
            if (inet_pton(
                    af, ip.c_str(),
                    &reinterpret_cast<struct sockaddr_in *>(&addr)->sin_addr) !=
                1) {
                fprintf(stderr, "invalid ip address\n");
                fflush(stderr);
                exit(1);
            }

        if (listen_mode) {
            if (udp_mode) {
                run_receiver_udp();
                return;
            }
            run_receiver();
        } else {
            if (udp_mode) {
                run_client_udp();
                return;
            }
            run_client();
        }
    }

  public:
    netSend(void) { fds.reserve(11); }
    ~netSend(void) {
        for (const auto &pl : fds) {
            if (pl.fd >= 0)
                close(pl.fd);
        }
        if (cl_fd >= 0)
            close(cl_fd);
    }

    void operator()(int argc, char **argv) { setup(argc, argv); }
};

int main(int argc, char **argv) {
    netSend ns;
    ns(argc, argv);
    return 0;
}
