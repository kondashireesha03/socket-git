#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <pthread.h>
#include <getopt.h>
#include <errno.h>
#include <time.h>

#define BUFFER_SIZE 1024

typedef enum {
    CLIENT_SUCCESS = 0,
    CLIENT_ERROR = -1
} ClientStatus;

typedef enum {
    ERR_NONE = 0,
    ERR_SOCKET_CREATE,
    ERR_CONNECT_FAIL,
    ERR_SEND_FAIL,
    ERR_RECEIVE_FAIL
} ClientError;

typedef struct {
    int socket;
    struct sockaddr_in server_addr;
    int is_running;
    pthread_t send_thread;
    pthread_t recv_thread;
    pthread_t timer_thread;
    int timer_interval;  // configurable interval
    ClientError last_error;
} Client;

// --- IP Validation ---
int is_valid_ip(const char *ip) {
    struct sockaddr_in sa;
    return inet_pton(AF_INET, ip, &(sa.sin_addr)) == 1;
}

// --- Port Validation ---
int is_valid_port(int port) {
    return (port >= 1024 && port <= 65535);
}

// --- Socket creation ---
int create_socket(Client *client) {
    int sock = socket(AF_INET, SOCK_STREAM, 0);
    if (sock < 0) {
        perror("Socket creation failed");
        client->last_error = ERR_SOCKET_CREATE;
        return CLIENT_ERROR;
    }
    client->last_error = ERR_NONE;
    return sock;
}

// --- Connect to server ---
int connect_to_server(Client *client) {
    if (connect(client->socket, (struct sockaddr *)&client->server_addr, sizeof(client->server_addr)) < 0) {
        perror("Connection failed");
        client->last_error = ERR_CONNECT_FAIL;
        return CLIENT_ERROR;
    }
    printf("Connected to server successfully.\n");
    client->last_error = ERR_NONE;
    return CLIENT_SUCCESS;
}

// --- Send message ---
ClientStatus send_message(Client *client, const char *message) {
    int rtc = send(client->socket, message, strlen(message), 0);
    if (rtc < 0) {
        perror("Message send failed");
        client->last_error = ERR_SEND_FAIL;
        return CLIENT_ERROR;
    }
    client->last_error = ERR_NONE;
    return CLIENT_SUCCESS;
}

// --- Receive message ---
ClientStatus receive_message(Client *client, char *buffer) {
    int bytes = recv(client->socket, buffer, BUFFER_SIZE - 1, 0);
    if (bytes <= 0) {
        client->last_error = ERR_RECEIVE_FAIL;
        return CLIENT_ERROR;
    }
    buffer[bytes] = '\0';
    printf("\nServer: %s\n", buffer);
    client->last_error = ERR_NONE;
    return CLIENT_SUCCESS;
}

// --- Sending thread ---
void *send_thread_func(void *arg) {
    Client *client = (Client *)arg;
    char msg[BUFFER_SIZE];

    while (client->is_running) {
        printf("\nEnter message (type 'bye' to exit): ");
        fflush(stdout);
        if (fgets(msg, BUFFER_SIZE, stdin)) {
            msg[strcspn(msg, "\n")] = '\0';
            if (strcmp(msg, "bye") == 0) {
                send_message(client, "bye");
                client->is_running = 0;
                shutdown(client->socket, SHUT_RDWR);
            } else {
                send_message(client, msg);
            }
        }
    }
    pthread_exit(NULL);
}

// --- Receiving thread ---
void *receive_thread_func(void *arg) {
    Client *client = (Client *)arg;
    char buffer[BUFFER_SIZE];
    while (client->is_running) {
        if (receive_message(client, buffer) == CLIENT_ERROR) {
            printf("\nServer disconnected or error occurred.\n");
            client->is_running = 0;
        }
    }
    pthread_exit(NULL);
}

// --- Timer thread (heartbeat) ---
void *timer_thread_func(void *arg) {
    Client *c = (Client *)arg;
    const char *msg = "I am alive";
    int count = 0;

    while (c->is_running && count < 3) {  // send 3 times
        struct timeval t = { .tv_sec = c->timer_interval, .tv_usec = 0 };
        select(0, NULL, NULL, NULL, &t);

        if (send(c->socket, msg, strlen(msg), 0) < 0) {
            perror("[TIMER] Heartbeat send failed");
            break;
        }
        count++;
    }

    printf("[TIMER] 3 heartbeats sent. Disconnecting client...\n");
    shutdown(c->socket, SHUT_RDWR);
    c->is_running = 0;
    pthread_exit(NULL);
}

// --- Help message ---
void print_help(const char *prog) {
    printf("Usage: %s [--i <server_ip>] [--p <server_port>] [--t <seconds>] [-h]\n", prog);
    printf("Options:\n");
    printf("  --i <server_ip>   : Server IP address (default: 127.0.0.1)\n");
    printf("  --p <server_port> : Server port (default: 8080)\n");
    printf("  --t <seconds>     : Timer interval for heartbeat (default: 5 seconds)\n");
    printf("  -h                : Show help message\n");
}

// --- Main ---
int main(int argc, char *argv[]) {
    int opt;
    char *server_ip = "127.0.0.1";
    int server_port = 8080;
    int timer_interval = 5;

    static struct option long_opts[] = {
        {"i", required_argument, 0, 'i'},
        {"p", required_argument, 0, 'p'},
        {"t", required_argument, 0, 't'},
        {"h", no_argument,       0, 'h'},
        {0, 0, 0, 0}
    };

    while ((opt = getopt_long(argc, argv, "i:p:t:h", long_opts, NULL)) != -1) {
        switch (opt) {
            case 'i': server_ip = optarg; break;
            case 'p': server_port = atoi(optarg); break;
            case 't': timer_interval = atoi(optarg); break;
            case 'h': print_help(argv[0]); return 0;
            default:
                fprintf(stderr, "Invalid option. Use -h for help.\n");
                return EXIT_FAILURE;
        }
    }

    //Validate IP and Port
    if (!is_valid_ip(server_ip)) {
        fprintf(stderr, "Error: Invalid IP address '%s'\n", server_ip);
        return EXIT_FAILURE;
    }
    if (!is_valid_port(server_port)) {
        fprintf(stderr, "Error: Invalid port '%d' (must be 1024–65535)\n", server_port);
        return EXIT_FAILURE;
    }

    Client *client = malloc(sizeof(Client));
    if (!client) {
        perror("malloc failed");
        return EXIT_FAILURE;
    }

    client->socket = create_socket(client);
    if (client->socket == CLIENT_ERROR) {
        free(client);
        return EXIT_FAILURE;
    }

    client->server_addr.sin_family = AF_INET;
    client->server_addr.sin_port = htons(server_port);
    inet_pton(AF_INET, server_ip, &client->server_addr.sin_addr);
    client->timer_interval = timer_interval;

    if (connect_to_server(client) == CLIENT_ERROR) {
        close(client->socket);
        free(client);
        return EXIT_FAILURE;
    }

    client->is_running = 1;

    pthread_create(&client->send_thread, NULL, send_thread_func, client);
    pthread_create(&client->recv_thread, NULL, receive_thread_func, client);
    pthread_create(&client->timer_thread, NULL, timer_thread_func, client);

    pthread_join(client->send_thread, NULL);
    pthread_join(client->recv_thread, NULL);
    pthread_join(client->timer_thread, NULL);

    close(client->socket);
    free(client);
    printf("Client exited cleanly.\n");
    return 0;
}

