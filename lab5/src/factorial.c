#include <stdio.h>
#include <stdlib.h>
#include <pthread.h>
#include <getopt.h>

// Глобальные переменные
long long result = 1; // Сюда будем собирать общий факториал
int mod;              // Модуль
pthread_mutex_t mutex = PTHREAD_MUTEX_INITIALIZER; // Наш мьютекс

// Структура для передачи границ потоку
struct ThreadArgs {
    int begin;
    int end;
};

// Функция, которую выполняет каждый поток
void* factorial_thread(void* arg) {
    struct ThreadArgs* args = (struct ThreadArgs*)arg;
    long long local_res = 1;

    // Считаем произведение своей части чисел
    for (int i = args->begin; i <= args->end; i++) {
        local_res = (local_res * i) % mod; 
    }

    // КРИТИЧЕСКАЯ СЕКЦИЯ: обновляем общий результат
    pthread_mutex_lock(&mutex);
    result = (result * local_res) % mod;
    pthread_mutex_unlock(&mutex);

    return NULL;
}

int main(int argc, char** argv) {
    int k = -1;
    int pnum = -1;
    mod = -1;

    // Парсинг аргументов (-k, --pnum, --mod)
    static struct option options[] = {
        {"k", required_argument, 0, 'k'},
        {"pnum", required_argument, 0, 'p'},
        {"mod", required_argument, 0, 'm'},
        {0, 0, 0, 0}
    };

    int opt;
    while ((opt = getopt_long(argc, argv, "k:p:m:", options, NULL)) != -1) {
        switch (opt) {
            case 'k': k = atoi(optarg); break;
            case 'p': pnum = atoi(optarg); break;
            case 'm': mod = atoi(optarg); break;
        }
    }

    if (k <= 0 || pnum <= 0 || mod <= 0) {
        printf("Usage: %s -k <num> --pnum <num> --mod <num>\n", argv[0]);
        return 1;
    }

    pthread_t threads[pnum];
    struct ThreadArgs args[pnum];
    
    // Вычисляем, сколько чисел достанется каждому потоку
    int items_per_thread = k / pnum;

    // Создаем потоки
    for (int i = 0; i < pnum; i++) {
        args[i].begin = i * items_per_thread + 1;
        // Последний поток забирает остаток
        args[i].end = (i == pnum - 1) ? k : (i + 1) * items_per_thread;

        if (pthread_create(&threads[i], NULL, factorial_thread, &args[i]) != 0) {
            perror("pthread_create");
            return 1;
        }
    }

    // Ждем завершения всех потоков
    for (int i = 0; i < pnum; i++) {
        pthread_join(threads[i], NULL);
    }

    printf("Factorial %d! mod %d = %lld\n", k, mod, result);
    return 0;
}