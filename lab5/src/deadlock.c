#include <stdio.h>
#include <pthread.h>
#include <unistd.h>

// Создаем два мьютекса 
pthread_mutex_t mutex1 = PTHREAD_MUTEX_INITIALIZER;
pthread_mutex_t mutex2 = PTHREAD_MUTEX_INITIALIZER;

// Функция для первого потока
void* thread1_func(void* arg) {
    printf("Поток 1: Захватываю Мьютекс 1...\n");
    pthread_mutex_lock(&mutex1);
    
    sleep(1); // Ждем 1 секунду, чтобы второй поток успел захватить свой мьютекс
    
    printf("Поток 1: Пытаюсь захватить Мьютекс 2...\n");
    pthread_mutex_lock(&mutex2); 
    
    printf("Поток 1: Успешно захватил оба!\n");
    pthread_mutex_unlock(&mutex2);
    pthread_mutex_unlock(&mutex1);
    return NULL;
}

// Функция для второго потока
void* thread2_func(void* arg) {
    printf("Поток 2: Захватываю Мьютекс 2...\n");
    pthread_mutex_lock(&mutex2);
    
    sleep(1); // Ждем 1 секунду
    
    printf("Поток 2: Пытаюсь захватить Мьютекс 1...\n");
    pthread_mutex_lock(&mutex1); // ТУТ МЫ ЗАСТРЯНЕМ НАВСЕГДА
    
    printf("Поток 2: Успешно захватил оба!\n");
    pthread_mutex_unlock(&mutex1);
    pthread_mutex_unlock(&mutex2);
    return NULL;
}

int main() {
    pthread_t t1, t2;

    printf("Запускаем потоки...\n");
    pthread_create(&t1, NULL, thread1_func, NULL);
    pthread_create(&t2, NULL, thread2_func, NULL);

    // Ждем завершения потоков
    pthread_join(t1, NULL);
    pthread_join(t2, NULL);

    printf("Это сообщение никогда не напечатается!\n");
    return 0;
}