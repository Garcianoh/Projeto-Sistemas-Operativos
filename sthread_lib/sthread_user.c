/* Simplethreads Instructional Thread Package
 * 
 * sthread_user.c - Implements the sthread API using user-level threads.
 *
 *    You need to implement the routines in this file.
 *
 * Change Log:
 * 2002-04-15        rick
 *   - Initial version.
 * 2005-10-12        jccc
 *   - Added semaphores, deleted conditional variables
 */

#include <stdlib.h>
#include <assert.h>
#include <stdio.h>

#include <sthread.h>
#include <sthread_user.h>
#include <sthread_ctx.h>
#include <sthread_time_slice.h>
#include <sthread_user.h>
#include "queue.h"

#define MAX_PRIORITY 15

struct _sthread {
  sthread_ctx_t *saved_ctx;
  sthread_start_func_t start_routine_ptr;
  long wake_time;
  int join_tid;
  void* join_ret;
  void* args;
  int tid; 
  
  //eslaclonamento
  int prioridade_atual;
  int prioridade_base;

  int quantum_restante;
  int quantum_base;

  int nice;

  int prioridade_dinamica;
};

typedef struct {
   queue_t *filas[MAX_PRIORITY];
} runqueue_t;


static runqueue_t *fila_ativas;  //threads prontas para executar
static runqueue_t *fila_expiradas; //threads que gastaram quantum
//static queue_t *exe_thr_list;         /* lista de threads executaveis */
static queue_t *dead_thr_list;        /* lista de threads "mortas" */
static queue_t *sleep_thr_list;
static queue_t *join_thr_list;
static queue_t *zombie_thr_list;
static struct _sthread *active_thr;   /* thread activa */
static int tid_gen;                   /* gerador de tid's */


#define CLOCK_TICK 100
static long Clock;


/*********************************************************************/
/* Part 1: Creating and Scheduling Threads                           */
/*********************************************************************/


void sthread_user_free(struct _sthread *thread);

//procedimento para fazer o recalculo
void recalcular_prioridade_quantum(struct _sthread *thr) {

   //tarefas fixas não mudam
   if(thr->prioridade_base >= 0 && thr->prioridade_base <= 4) {

      thr->prioridade_dinamica = thr->prioridade_base;
      thr->quantum_restante = thr->quantum_base;

      return;
   }

   int quantum_por_sobrou = thr->quantum_restante;

   //novo quantum
   thr->quantum_restante = thr->quantum_base + (quantum_por_sobrou / 2);

   //nova prioridade
   thr->prioridade_dinamica = thr->prioridade_base - quantum_por_sobrou + thr->nice;

   //limitar entre 5 e 14
   if(thr->prioridade_dinamica < 5)
      thr->prioridade_dinamica = 5;

   if(thr->prioridade_dinamica > 14)
      thr->prioridade_dinamica = 14;
}

//função auxiliar
runqueue_t *create_runqueue(void) {
   runqueue_t *rq = malloc(sizeof(runqueue_t));

   for(int i=0; i<MAX_PRIORITY; i++) {
      rq->filas[i] = create_queue();
   }

   return rq;
}

void sthread_aux_start(void){
  splx(LOW);
  active_thr->start_routine_ptr(active_thr->args);
  sthread_user_exit((void*)0);
}

//função para escolher outra tarefa
struct _sthread *escolher_proxima_thread(void)
{
    for(int i = 0; i < MAX_PRIORITY; i++) {

        if(!queue_is_empty(fila_ativas->filas[i])) {

            return queue_remove(fila_ativas->filas[i]);
        }
    }

    // troca épocas
    runqueue_t *tmp = fila_ativas;
    fila_ativas = fila_expiradas;
    fila_expiradas = tmp;

    // tenta novamente
    for(int i = 0; i < MAX_PRIORITY; i++) {

        if(!queue_is_empty(fila_ativas->filas[i])) {

         struct _sthread *t = queue_remove(fila_ativas->filas[i]);
         //t->quantum_restante = t->quantum_base;
         return t;

            //return queue_remove(fila_ativas->filas[i]);
        }
    }

    return NULL;
}

//função pra percorer a fila exe_thr_list para encontrar a fila com maior prioridade
/*struct _sthread *escolher_proxima_thread(void) {
   if(queue_is_empty(exe_thr_list)) {
      return NULL;
   }

   queue_t *fila_temporaria = create_queue();

   struct _sthread *melhor_thread = NULL;
   int melhor_prioridade = -99999;

   while(!queue_is_empty(exe_thr_list)) {

      struct _sthread *thread = queue_remove(exe_thr_list);

      if(thread->prioridade_dinamica > melhor_prioridade) {
         if(melhor_thread != NULL) {
            queue_insert(fila_temporaria, melhor_thread);
         }
         melhor_thread = thread;
         melhor_prioridade = thread->prioridade_dinamica;

      } else {
         queue_insert(fila_temporaria, thread);
      }
   }

   //para devolver resto da fila
   while(!queue_is_empty(fila_temporaria)) {
      queue_insert(exe_thr_list, queue_remove(fila_temporaria));
   }

   delete_queue(fila_temporaria);

   //re-inserir a thread escolhida
   //queue_insert(exe_thr_list, melhor_thread);

   return melhor_thread;
} */

struct _sthread *remover_proxima_thread(void)
{
   for(int i = 0; i < MAX_PRIORITY; i++) {

      if(!queue_is_empty(fila_ativas->filas[i])) {

         return queue_remove(fila_ativas->filas[i]);
      }
   }

   return NULL;
}

void check_preemption(void)
{
    splx(HIGH);

    struct _sthread *next = remover_proxima_thread();

    if(next == NULL) {
        splx(LOW);
        return;
    }

    if(next->prioridade_dinamica < active_thr->prioridade_dinamica) {

        struct _sthread *old = active_thr;

        queue_insert(
            fila_ativas->filas[old->prioridade_dinamica],
            old
        );

        active_thr = next;

        sthread_switch(
            old->saved_ctx,
            active_thr->saved_ctx
        );

    } else {

        queue_insert(
            fila_ativas->filas[next->prioridade_dinamica],
            next
        );
    }

    splx(LOW);
}

/*void check_preemption(void)
{
    //struct _sthread *next = escolher_proxima_thread();
    struct _sthread *next = remover_proxima_thread();

    if (next == NULL) return;

    if (next->prioridade_dinamica < active_thr->prioridade_dinamica) {

        struct _sthread *old = active_thr;

        queue_insert(
            fila_ativas->filas[active_thr->prioridade_dinamica],
            active_thr
        );

        active_thr = next;

        sthread_switch(old->saved_ctx, active_thr->saved_ctx);
    }
}*/


void sthread_user_dispatcher(void);

void sthread_user_init(void) {

  //exe_thr_list = create_queue();
  fila_ativas = create_runqueue();
  fila_expiradas = create_runqueue();

  dead_thr_list = create_queue();
  sleep_thr_list = create_queue();
  join_thr_list = create_queue();
  zombie_thr_list = create_queue();
  tid_gen = 1;

  struct _sthread *main_thread = malloc(sizeof(struct _sthread));
  main_thread->start_routine_ptr = NULL;
  main_thread->args = NULL;
  main_thread->saved_ctx = sthread_new_blank_ctx();
  main_thread->wake_time = 0;
  main_thread->join_tid = 0;
  main_thread->join_ret = NULL;
  main_thread->tid = tid_gen++;

  //inicializando os novos campos adicionados na estrutura sthread
  main_thread->prioridade_base = 5;
  main_thread->prioridade_atual = 5;

  main_thread->quantum_base = 5;
  main_thread->quantum_restante = 5;

  main_thread->nice = 0;

  main_thread->prioridade_dinamica = 5;

  //inicialização terminada
  
  active_thr = main_thread;

  Clock = 1;
  sthread_time_slices_init(sthread_user_dispatcher, CLOCK_TICK);
}


sthread_t sthread_user_create(sthread_start_func_t start_routine, void *arg, int priority)
{
  struct _sthread *new_thread = (struct _sthread*)malloc(sizeof(struct _sthread));
  sthread_ctx_start_func_t func = sthread_aux_start;
  new_thread->args = arg;
  new_thread->start_routine_ptr = start_routine;
  new_thread->wake_time = 0;
  new_thread->join_tid = 0;
  new_thread->join_ret = NULL;
  new_thread->saved_ctx = sthread_new_ctx(func);

  //inicializando as novas variaveis adicionadas na struct
  new_thread->prioridade_base = priority;
  new_thread->prioridade_atual = priority;

  new_thread->quantum_base = 5;
  new_thread->quantum_restante = 5;

  new_thread->nice = 0;

  new_thread->prioridade_dinamica = priority;
  //fim das inicializações
  
  splx(HIGH);
  new_thread->tid = tid_gen++;
  queue_insert(fila_ativas->filas[new_thread->prioridade_dinamica], new_thread);
  check_preemption();
  splx(LOW);
  return new_thread;
}


void sthread_user_exit(void *ret) {
  splx(HIGH);
   
   //int is_zombie = 1;
   int has_joiners = 0;

   // unblock threads waiting in the join list
   queue_t *tmp_queue = create_queue();   
   while (!queue_is_empty(join_thr_list)) {
      struct _sthread *thread = queue_remove(join_thr_list);
     
      printf("Test join list: join_tid=%d, active->tid=%d\n", thread->join_tid, active_thr->tid);
      if (thread->join_tid == active_thr->tid) {
         thread->join_ret = ret;
         queue_insert(fila_ativas->filas[thread->prioridade_dinamica], thread);
         //queue_insert(exe_thr_list,thread);
         has_joiners = 1;
         //is_zombie = 0;
      } else {
         queue_insert(tmp_queue,thread);
      }
   }
   delete_queue(join_thr_list);
   join_thr_list = tmp_queue;
 
   if (!has_joiners) {
      queue_insert(zombie_thr_list, active_thr);
   } else {
      queue_insert(dead_thr_list, active_thr);
   }
   
/* pode acontecer se a unica thread em execucao fizer */
/* sthread_exit(0). Este codigo garante que o programa sai bem. */
   int vazia = 1;

   for(int i = 0; i < MAX_PRIORITY; i++) {

      if(!queue_is_empty(fila_ativas->filas[i])) {

         vazia = 0;
         break;
      }
   }

   if(vazia) {

      for(int i = 0; i < MAX_PRIORITY; i++) {

         if(!queue_is_empty(fila_expiradas->filas[i])) {

            vazia = 0;
            break;
         }
      }
   }

   if(vazia) {

      delete_queue(dead_thr_list);

      sthread_user_free(active_thr);

      printf("Sem threads executáveis!\n");

      exit(0);
   }
   /*if(queue_is_empty(exe_thr_list)){
    free(exe_thr_list);              
    delete_queue(dead_thr_list);
    sthread_user_free(active_thr);
    printf("Exec queue is empty!\n");
    exit(0);
  }*/

  
   // remove from exec list
   struct _sthread *old_thr = active_thr;
   active_thr = escolher_proxima_thread();

   if (active_thr == NULL) {
      printf("ERRO: não há threads para executar\n");
      exit(1);
   }

   sthread_switch(old_thr->saved_ctx, active_thr->saved_ctx);

   splx(LOW);
}


void sthread_user_dispatcher(void) {

   Clock++;

   //acordar threads adormecidas
   queue_t *tmp_queue = create_queue();

   while (!queue_is_empty(sleep_thr_list)) {
      struct _sthread *thread = queue_remove(sleep_thr_list);

      if(thread->wake_time <= Clock) {
         thread->wake_time = 0;

         queue_insert(fila_ativas->filas[thread->prioridade_dinamica], thread);
         check_preemption();
      } else {
         queue_insert(tmp_queue, thread);
      }
   }

   delete_queue(sleep_thr_list);
   sleep_thr_list = tmp_queue;

   //consumir quantum
   active_thr->quantum_restante--;

   //ver se quantum terminou?
   if(active_thr->quantum_restante <= 0) {
      recalcular_prioridade_quantum(active_thr);

      //mover para fila de expiradas
      queue_insert(fila_expiradas->filas[active_thr->prioridade_dinamica], active_thr);

      struct _sthread *old_thr = active_thr;

      active_thr = escolher_proxima_thread();

      if(active_thr == NULL) {
         printf("Erro: sem threads\n");
         exit(1);
      }

      sthread_switch(old_thr->saved_ctx, active_thr->saved_ctx);
   }else {
      sthread_user_yield();
   }
}


/*void sthread_user_dispatcher(void)
{
   Clock++;

   queue_t *tmp_queue = create_queue();   

   while (!queue_is_empty(sleep_thr_list)) {
      struct _sthread *thread = queue_remove(sleep_thr_list);
      
      if (thread->wake_time == Clock) {
         thread->wake_time = 0;
         queue_insert(exe_thr_list,thread);
      } else {
         queue_insert(tmp_queue,thread);
      }
   }
   delete_queue(sleep_thr_list);
   sleep_thr_list = tmp_queue;
   
   sthread_user_yield();
}*/

void sthread_user_yield(void)
{
    splx(HIGH);

    struct _sthread *old_thr = active_thr;

    // recoloca thread atual na fila
    queue_insert(
        fila_ativas->filas[old_thr->prioridade_dinamica],
        old_thr
    );

    // escolhe próxima
    active_thr = escolher_proxima_thread();

    if(active_thr == NULL) {
        printf("Não há threads para executar\n");
        exit(1);
    }

    // só troca se for thread diferente
    if(active_thr != old_thr) {

        sthread_switch(
            old_thr->saved_ctx,
            active_thr->saved_ctx
        );
    }

    splx(LOW);
}

//adicionar ou implementar sthread_nice
//para alterar o valor de nice da thread atual
//retornar a prioridade que a thread terá na próxima época caso esgote o quantum
//com os limites entre 0 e 10
int sthread_user_nice(int nice)
{
    if(nice < 0 || nice > 10)
        return -1;

    active_thr->nice = nice;

    int futura_prioridade =
        active_thr->prioridade_base
        - active_thr->quantum_restante
        + nice;

    if(futura_prioridade < 5)
        futura_prioridade = 5;

    if(futura_prioridade > 14)
        futura_prioridade = 14;

    return futura_prioridade;
}

/*int sthread_user_nice(int nice)
{
    splx(HIGH);

    if (nice < 0 || nice > 10) {
        splx(LOW);
        return -1;
    }

    int old_prio = active_thr->prioridade_dinamica;

    active_thr->nice = nice;

    recalcular_prioridade_quantum(active_thr);

    // se mudou prioridade, reposiciona na runqueue
    if (old_prio != active_thr->prioridade_dinamica) {

        queue_insert(
            fila_ativas->filas[active_thr->prioridade_dinamica],
            active_thr
        );

        struct _sthread *old = active_thr;
        active_thr = escolher_proxima_thread();

        if (active_thr == NULL) {
            printf("Erro: sem threads\n");
            exit(1);
        }

        sthread_switch(old->saved_ctx, active_thr->saved_ctx);
    }

    splx(LOW);

    return active_thr->prioridade_dinamica;
}*/


/*void sthread_user_yield(void)
{
  splx(HIGH);
  struct _sthread *old_thr;
  old_thr = active_thr;
  queue_insert(exe_thr_list, old_thr);
  active_thr = escolher_proxima_thread();

  if(active_thr == NULL) {
   printf("Não há threads para executar\n");
   exit(1);
  }

  sthread_switch(old_thr->saved_ctx, active_thr->saved_ctx);
  splx(LOW);
}*/




void sthread_user_free(struct _sthread *thread)
{
  sthread_free_ctx(thread->saved_ctx);
  free(thread);
}


/*********************************************************************/
/* Part 2: Join and Sleep Primitives                                 */
/*********************************************************************/

int sthread_user_join(sthread_t thread, void **value_ptr)
{
   /* suspends execution of the calling thread until the target thread
      terminates, unless the target thread has already terminated.
      On return from a successful pthread_join() call with a non-NULL 
      value_ptr argument, the value passed to pthread_exit() by the 
      terminating thread is made available in the location referenced 
      by value_ptr. When a pthread_join() returns successfully, the 
      target thread has been terminated. The results of multiple 
      simultaneous calls to pthread_join() specifying the same target 
      thread are undefined. If the thread calling pthread_join() is 
      canceled, then the target thread will not be detached. 

      If successful, the pthread_join() function returns zero. 
      Otherwise, an error number is returned to indicate the error. */

   
   splx(HIGH);
   // checks if the thread to wait is zombie
   int found = 0;
   queue_t *tmp_queue = create_queue();
   while (!queue_is_empty(zombie_thr_list)) {
      struct _sthread *zthread = queue_remove(zombie_thr_list);
      if (thread->tid == zthread->tid) {

         if(value_ptr != NULL)
            *value_ptr = zthread->join_ret;

         queue_insert(dead_thr_list,zthread);
         found = 1;

      } else {
         queue_insert(tmp_queue,zthread);
      }
   }
   delete_queue(zombie_thr_list);
   zombie_thr_list = tmp_queue;
  
   if (found) {
       splx(LOW);
       return 0;
   }

   
   // search active queue
   if (active_thr->tid == thread->tid) {
      found = 1;
   }
   
   queue_element_t *qe = NULL;
   // search active runqueue
   for(int i = 0; i < MAX_PRIORITY && !found; i++) {

      qe = fila_ativas->filas[i]->first;

      while(qe != NULL) {

         if(qe->thread->tid == thread->tid) {

            found = 1;
            break;
         }

         qe = qe->next;
      }
   }

   // search exe
   /*qe = exe_thr_list->first;
   while (!found && qe != NULL) {
      if (qe->thread->tid == thread->tid) {
         printf("Found in exe: tid=%d\n", thread->tid);
         found = 1;
      }
      qe = qe->next;
   }*/

   // search sleep
   qe = sleep_thr_list->first;
   while (!found && qe != NULL) {
      if (qe->thread->tid == thread->tid) {
         found = 1;
      }
      qe = qe->next;
   }

   // search join
   qe = join_thr_list->first;
   while (!found && qe != NULL) {
      if (qe->thread->tid == thread->tid) {
         found = 1;
      }
      qe = qe->next;
   }

   // if found blocks until thread ends
   if (!found) {
      splx(LOW);
      return -1;
   } else {
      active_thr->join_tid = thread->tid;
      
      struct _sthread *old_thr = active_thr;
      queue_insert(join_thr_list, old_thr);
      active_thr = escolher_proxima_thread();
      printf ("Active is 0:%d\n", (active_thr == NULL));
      printf ("Old is 0:%d\n", (old_thr == NULL));

      if(active_thr == NULL) {
         printf("Erro: não há threads para executar\n");
         exit(1);
      }

      sthread_switch(old_thr->saved_ctx, active_thr->saved_ctx);
  
      /*if(value_ptr != NULL)
      *value_ptr = khjh->join_ret;*/
   }
   
   splx(LOW);
   return 0;
}


int sthread_user_sleep(int time)
{
   splx(HIGH);
   
   long num_ticks = 10 * time / CLOCK_TICK;
   if (num_ticks == 0) {
      splx(LOW);
      
      return 0;
   }
   
   active_thr->wake_time = Clock + num_ticks;

   queue_insert(sleep_thr_list,active_thr); 
   sthread_t old_thr = active_thr;
   active_thr = escolher_proxima_thread();

   if(active_thr == NULL) {
      printf("Erro: não há threads para executar\n");
      exit(1);
   }

   sthread_switch(old_thr->saved_ctx, active_thr->saved_ctx);
   
   splx(LOW);
   return 0;
}

/* --------------------------------------------------------------------------*
 * Synchronization Primitives                                                *
 * ------------------------------------------------------------------------- */

/*
 * Mutex implementation
 */

struct _sthread_mutex
{
  lock_t l;
  struct _sthread *thr;
  queue_t* queue;
};

sthread_mutex_t sthread_user_mutex_init()
{
  sthread_mutex_t lock;

  if(!(lock = malloc(sizeof(struct _sthread_mutex)))){
    printf("Error in creating mutex\n");
    return 0;
  }

  /* mutex initialization */
  lock->l=0;
  lock->thr = NULL;
  lock->queue = create_queue();
  
  return lock;
}

void sthread_user_mutex_free(sthread_mutex_t lock)
{
  delete_queue(lock->queue);
  free(lock);
}

void sthread_user_mutex_lock(sthread_mutex_t lock)
{
  while(atomic_test_and_set(&(lock->l))) {}

  if(lock->thr == NULL){
    lock->thr = active_thr;

    atomic_clear(&(lock->l));
  } else {
    queue_insert(lock->queue, active_thr);

    //remove da fila de execução
    /*queue_t *tmp = create_queue();

    while(!queue_is_empty(exe_thr_list)) {
      struct _sthread *t = queue_remove(exe_thr_list);
      if(t != active_thr) {
         queue_insert(tmp, t);
      }
    }

    delete_queue(exe_thr_list);
    exe_thr_list = tmp;*/
    
    atomic_clear(&(lock->l));

    splx(HIGH);
    struct _sthread *old_thr;
    old_thr = active_thr;
    //queue_insert(exe_thr_list, old_thr);
    active_thr = escolher_proxima_thread();

    if(active_thr == NULL) {
      printf("Erro: não há threads para executar\n");
      exit(1);
    }


    sthread_switch(old_thr->saved_ctx, active_thr->saved_ctx);

    splx(LOW);
  }
}

void sthread_user_mutex_unlock(sthread_mutex_t lock)
{
  if(lock->thr!=active_thr){
    printf("unlock without lock!\n");
    return;
  }

  while(atomic_test_and_set(&(lock->l))) {}

  if(queue_is_empty(lock->queue)){
    lock->thr = NULL;
  } else {
    lock->thr = queue_remove(lock->queue);
    queue_insert(fila_ativas->filas[lock->thr->prioridade_dinamica], lock->thr);
    check_preemption();
    //queue_insert(exe_thr_list, lock->thr);
  }

  atomic_clear(&(lock->l));
}

/*
 * Monitor implementation
 */

struct _sthread_mon {
 	sthread_mutex_t mutex;
	queue_t* queue;
};

sthread_mon_t sthread_user_monitor_init()
{
  sthread_mon_t mon;
  if(!(mon = malloc(sizeof(struct _sthread_mon)))){
    printf("Error creating monitor\n");
    return 0;
  }

  mon->mutex = sthread_user_mutex_init();
  mon->queue = create_queue();
  return mon;
}

void sthread_user_monitor_free(sthread_mon_t mon)
{
  sthread_user_mutex_free(mon->mutex);
  delete_queue(mon->queue);
  free(mon);
}

void sthread_user_monitor_enter(sthread_mon_t mon)
{
  sthread_user_mutex_lock(mon->mutex);
}

void sthread_user_monitor_exit(sthread_mon_t mon)
{
  sthread_user_mutex_unlock(mon->mutex);
}

void sthread_user_monitor_wait(sthread_mon_t mon)
{
  struct _sthread *temp;

  if(mon->mutex->thr != active_thr){
    printf("monitor wait called outside monitor\n");
    return;
  }

  /* inserts thread in queue of blocked threads */
  temp = active_thr;
  queue_insert(mon->queue, temp);

  /* exits mutual exclusion region */
  sthread_user_mutex_unlock(mon->mutex);

	splx(HIGH);
	struct _sthread *old_thr;
	old_thr = active_thr;
	//queue_insert(exe_thr_list, old_thr);
	active_thr = escolher_proxima_thread();

   if(active_thr == NULL) {
      printf("Erro: não há threads para executar\n");
      exit(1);
   }


	sthread_switch(old_thr->saved_ctx, active_thr->saved_ctx);
	splx(LOW);
}

void sthread_user_monitor_signal(sthread_mon_t mon)
{
  struct _sthread *temp;

  if(mon->mutex->thr != active_thr){
    printf("monitor signal called outside monitor\n");
    return;
  }

  while(atomic_test_and_set(&(mon->mutex->l))) {}
  if(!queue_is_empty(mon->queue)){
    /* changes blocking queue for thread */
    temp = queue_remove(mon->queue);
    queue_insert(fila_ativas->filas[temp->prioridade_dinamica], temp);
    //queue_insert(mon->mutex->queue, temp);
  }
  atomic_clear(&(mon->mutex->l));
}




/* The following functions are dummies to 
 * highlight the fact that pthreads do not
 * include monitors.
 */

sthread_mon_t sthread_dummy_monitor_init()
{
   printf("WARNING: pthreads do not include monitors!\n");
   return NULL;
}


void sthread_dummy_monitor_free(sthread_mon_t mon)
{
   printf("WARNING: pthreads do not include monitors!\n");
}


void sthread_dummy_monitor_enter(sthread_mon_t mon)
{
   printf("WARNING: pthreads do not include monitors!\n");
}


void sthread_dummy_monitor_exit(sthread_mon_t mon)
{
   printf("WARNING: pthreads do not include monitors!\n");
}


void sthread_dummy_monitor_wait(sthread_mon_t mon)
{
   printf("WARNING: pthreads do not include monitors!\n");
}


void sthread_dummy_monitor_signal(sthread_mon_t mon)
{
   printf("WARNING: pthreads do not include monitors!\n");
}

void sthread_user_dump(void)
{
    printf("=== dump start ===\n");

    printf("active thread\n");

    if(active_thr != NULL) {

        printf("id: %d\n", active_thr->tid);

        printf("priority: %d\n",
               active_thr->prioridade_dinamica);

        printf("quantum: %d\n",
               active_thr->quantum_restante);
    }

    printf("active runqueue\n");

    for(int i = 0; i < MAX_PRIORITY; i++) {

        printf("[%d]", i);

        queue_element_t *qe =
            fila_ativas->filas[i]->first;

        while(qe != NULL) {

            struct _sthread *t = qe->thread;

            printf(" %d,%d",
                   t->tid,
                   t->quantum_restante);

            qe = qe->next;
        }

        printf("\n");
    }

    printf("expired runqueue\n");

    for(int i = 0; i < MAX_PRIORITY; i++) {

        printf("[%d]", i);

        queue_element_t *qe =
            fila_expiradas->filas[i]->first;

        while(qe != NULL) {

            struct _sthread *t = qe->thread;

            printf(" %d,%d",
                   t->tid,
                   t->quantum_restante);

            qe = qe->next;
        }

        printf("\n");
    }

    printf("blocked list\n");

    queue_element_t *qe;

    qe = sleep_thr_list->first;

    while(qe != NULL) {

        struct _sthread *t = qe->thread;

        printf("%d,%d ",
               t->tid,
               t->quantum_restante);

        qe = qe->next;
    }

    qe = join_thr_list->first;

    while(qe != NULL) {

        struct _sthread *t = qe->thread;

        printf("%d,%d ",
               t->tid,
               t->quantum_restante);

        qe = qe->next;
    }

    printf("\n");

    printf("=== dump end ===\n");
}

