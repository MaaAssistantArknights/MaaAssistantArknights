#include "task_queue_wine.h"
#include <pthread.h>
#include <stdatomic.h>
#include <stdlib.h>

// clang-format off
#include <windef.h>
#include <winbase.h>

// clang-format on

typedef struct _TaskQueueWorkerWine
{
    TaskQueueWorker base;
    atomic_int ref_count;
    pthread_t posix_thread;
    pthread_mutex_t start_mutex;
    pthread_cond_t start_cond;
    int started;
} TaskQueueWorkerWine;

static void task_queue_worker_wine_addref(TaskQueueWorker* worker)
{
    TaskQueueWorkerWine* worker_wine = (TaskQueueWorkerWine*)worker;
    atomic_fetch_add(&worker_wine->ref_count, 1);
}

static void task_queue_worker_wine_release(TaskQueueWorker* worker)
{
    TaskQueueWorkerWine* worker_wine = (TaskQueueWorkerWine*)worker;
    if (atomic_fetch_sub(&worker_wine->ref_count, 1) == 1) {
        pthread_cond_destroy(&worker_wine->start_cond);
        pthread_mutex_destroy(&worker_wine->start_mutex);
        free(worker_wine);
    }
}

static void task_queue_worker_wine_join(TaskQueueWorker* worker)
{
    TaskQueueWorkerWine* worker_wine = (TaskQueueWorkerWine*)worker;
    pthread_join(worker_wine->posix_thread, NULL);
}

static DWORD WINAPI worker(void* arg)
{
    TaskQueueWorkerWine* worker = arg;
    pthread_mutex_lock(&worker->start_mutex);
    worker->posix_thread = pthread_self();
    worker->started = 1;
    pthread_cond_signal(&worker->start_cond);
    pthread_mutex_unlock(&worker->start_mutex);

    TaskQueue* queue = worker->base.queue;
    while (1) {
        Task* task = task_queue_pop(queue);
        if (task == NULL) {
            break;
        }
        task_invoke(task);
        task_release(task);
    }
    return 0;
}

TaskQueueWorker* task_queue_worker_wine_new(TaskQueue* queue)
{
    TaskQueueWorkerWine* worker_wine = calloc(1, sizeof(TaskQueueWorkerWine));
    if (!worker_wine) {
        return NULL;
    }
    worker_wine->base.queue = queue;
    worker_wine->base.addref = task_queue_worker_wine_addref;
    worker_wine->base.release = task_queue_worker_wine_release;
    worker_wine->base.join = task_queue_worker_wine_join;
    atomic_init(&worker_wine->ref_count, 1);
    pthread_mutex_init(&worker_wine->start_mutex, NULL);
    pthread_cond_init(&worker_wine->start_cond, NULL);
    worker_wine->started = 0;
    HANDLE thr = CreateThread(NULL, 0, worker, worker_wine, 0, NULL);
    if (thr == NULL) {
        pthread_cond_destroy(&worker_wine->start_cond);
        pthread_mutex_destroy(&worker_wine->start_mutex);
        free(worker_wine);
        return NULL;
    }
    CloseHandle(thr);

    pthread_mutex_lock(&worker_wine->start_mutex);
    while (!worker_wine->started) {
        pthread_cond_wait(&worker_wine->start_cond, &worker_wine->start_mutex);
    }
    pthread_mutex_unlock(&worker_wine->start_mutex);

    return (TaskQueueWorker*)worker_wine;
}
