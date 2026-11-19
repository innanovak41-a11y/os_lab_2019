#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <stdint.h>
#include <pthread.h>

#include <errno.h>
#include <getopt.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/ip.h>
#include <sys/socket.h>
#include <sys/types.h>

#include "common.h" 

struct Server {
  char ip[255];
  int port;
};

// Структура для потока (чтобы передать данные в функцию)
struct ThreadArgs {
    struct Server server;
    uint64_t begin;
    uint64_t end;
    uint64_t mod;
    uint64_t *global_result;
    pthread_mutex_t *mutex;
};

bool ConvertStringToUI64(const char *str, uint64_t *val) {
  char *end = NULL;
  unsigned long long i = strtoull(str, &end, 10);
  if (errno == ERANGE) {
    fprintf(stderr, "Out of uint64_t range: %s\n", str);
    return false;
  }

  if (errno != 0)
    return false;

  *val = i;
  return true;
}

void* connect_to_server(void *arg) {
    struct ThreadArgs *args = (struct ThreadArgs*)arg;
    struct hostent *hostname = gethostbyname(args->server.ip);
    if (hostname == NULL) {
        fprintf(stderr, "gethostbyname failed with %s\n", args->server.ip);
        return NULL;
    }

    struct sockaddr_in server;
    server.sin_family = AF_INET;
    server.sin_port = htons(args->server.port);
    server.sin_addr.s_addr = *((unsigned long *)hostname->h_addr);

    int sck = socket(AF_INET, SOCK_STREAM, 0);
    if (sck < 0) {
        fprintf(stderr, "Socket creation failed!\n");
        return NULL;
    }

    if (connect(sck, (struct sockaddr *)&server, sizeof(server)) < 0) {
        fprintf(stderr, "Connection failed to %s:%d\n", args->server.ip, args->server.port);
        close(sck);
        return NULL;
    }

    // Отправляем задачу (begin, end, mod)
    char task[sizeof(uint64_t) * 3];
    memcpy(task, &args->begin, sizeof(uint64_t));
    memcpy(task + sizeof(uint64_t), &args->end, sizeof(uint64_t));
    memcpy(task + 2 * sizeof(uint64_t), &args->mod, sizeof(uint64_t));

    if (send(sck, task, sizeof(task), 0) < 0) {
        fprintf(stderr, "Send failed\n");
        close(sck);
        return NULL;
    }

    // Получаем ответ
    char response[sizeof(uint64_t)];
    if (recv(sck, response, sizeof(response), 0) < 0) {
        fprintf(stderr, "Recieve failed\n");
        close(sck);
        return NULL;
    }

    uint64_t answer = 0;
    memcpy(&answer, response, sizeof(uint64_t));

    // Обновляем общий результат под защитой мьютекса
    pthread_mutex_lock(args->mutex);
    *args->global_result = MultModulo(*args->global_result, answer, args->mod);
    pthread_mutex_unlock(args->mutex);

    close(sck);
    return NULL;
}

int main(int argc, char **argv) {
  uint64_t k = -1;
  uint64_t mod = -1;
  char servers[255] = {'\0'}; 

  while (true) {
    int current_optind = optind ? optind : 1;

    static struct option options[] = {{"k", required_argument, 0, 0},
                                      {"mod", required_argument, 0, 0},
                                      {"servers", required_argument, 0, 0},
                                      {0, 0, 0, 0}};

    int option_index = 0;
    int c = getopt_long(argc, argv, "", options, &option_index);

    if (c == -1)
      break;

    switch (c) {
    case 0: {
      switch (option_index) {
      case 0:
        ConvertStringToUI64(optarg, &k);
        break;
      case 1:
        ConvertStringToUI64(optarg, &mod);
        break;
      case 2:
        memcpy(servers, optarg, strlen(optarg));
        break;
      default:
        printf("Index %d is out of options\n", option_index);
      }
    } break;

    case '?':
      printf("Arguments error\n");
      break;
    default:
      fprintf(stderr, "getopt returned character code 0%o?\n", c);
    }
  }

  if (k == -1 || mod == -1 || !strlen(servers)) {
    fprintf(stderr, "Using: %s --k 1000 --mod 5 --servers /path/to/file\n",
            argv[0]);
    return 1;
  }

  // TODO: for one server here, rewrite with servers from file
    // Читаем файл со списком серверов
  FILE *f = fopen(servers, "r");
  if (!f) {
      fprintf(stderr, "Cannot open servers file: %s\n", servers);
      return 1;
  }
  
  unsigned int servers_num = 0;
  struct Server *to = malloc(sizeof(struct Server) * 100); // Максимум 100 серверов
  char line[255];
  
  while (fgets(line, sizeof(line), f)) {
      char ip[255];
      int port;
      if (sscanf(line, "%[^:]:%d", ip, &port) == 2) {
          strcpy(to[servers_num].ip, ip);
          to[servers_num].port = port;
          servers_num++;
      }
  }
  fclose(f);

  if (servers_num == 0) {
      fprintf(stderr, "No servers in file\n");
      return 1;
  }

  // Создаем потоки (по одному на каждый сервер)
  pthread_t threads[servers_num];
  struct ThreadArgs args[servers_num];
  uint64_t global_result = 1;
  pthread_mutex_t mutex = PTHREAD_MUTEX_INITIALIZER;

  // Делим факториал на части
  uint64_t step = k / servers_num;

  for (unsigned int i = 0; i < servers_num; i++) {
      args[i].server = to[i];
      args[i].begin = i * step + 1;
      args[i].end = (i == servers_num - 1) ? k : (i + 1) * step;
      args[i].mod = mod;
      args[i].global_result = &global_result;
      args[i].mutex = &mutex;

      if (pthread_create(&threads[i], NULL, connect_to_server, &args[i]) != 0) {
          perror("pthread_create");
      }
  }

  // Ждем, пока все потоки (серверы) закончат
  for (unsigned int i = 0; i < servers_num; i++) {
      pthread_join(threads[i], NULL);
  }

  printf("answer: %llu\n", global_result);
  free(to);

  return 0;
}