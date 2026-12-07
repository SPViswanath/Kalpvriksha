/*
 * FCFS Based OS Process Scheduling Simulator
 * - PCB stored in a HashMap (separate chaining, key = PID)
 * - Ready / Waiting / Terminated queues (linked lists)
 * - 1 tick = 1 time unit (sleep(1) per tick; use -f flag to skip sleeping)
 *
 * Compile : gcc -Wall -o scheduler scheduler.c
 * Run     : ./scheduler        (or ./scheduler -f   for fast mode, no sleep)
 *
 * Input (one per line, finish with EOF / Ctrl+D (Ctrl+Z on Windows) or the word RUN):
 *   <process_name> <pid> <burst_time> <io_start_time> <io_duration>
 *   KILL <pid> <kill_time>
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <stdbool.h>
#ifdef _WIN32
#include <windows.h>
#define SLEEP_ONE_SEC() Sleep(1000)
#else
#include <unistd.h>
#define SLEEP_ONE_SEC() sleep(1)
#endif

#define HASH_SIZE   101
#define NAME_LEN    64
#define LINE_LEN    256
#define MAX_KILLS   1000

typedef enum { READY, RUNNING, WAITING, TERMINATED } State;

/* ---------------- PCB ---------------- */
typedef struct PCB {
    char  name[NAME_LEN];
    int   pid;
    int   burst_time;      /* total CPU burst                          */
    int   io_start;        /* CPU time after which I/O begins (0=none) */
    int   io_duration;     /* length of the I/O                        */
    int   executed;        /* CPU ticks executed so far                */
    int   io_remaining;    /* I/O ticks remaining                      */
    int   io_done_time;    /* I/O ticks actually spent                 */
    bool  io_started;      /* I/O already triggered once               */
    int   completion_time;
    int   turnaround_time;
    int   waiting_time;
    bool  killed;
    State state;
} PCB;

/* ---------------- HashMap ---------------- */
typedef struct HNode {
    PCB *pcb;
    struct HNode *next;
} HNode;

static HNode *hashTable[HASH_SIZE];

static int hashFn(int pid) { return (pid % HASH_SIZE + HASH_SIZE) % HASH_SIZE; }

static PCB *hashFind(int pid) {
    for (HNode *n = hashTable[hashFn(pid)]; n; n = n->next)
        if (n->pcb->pid == pid) return n->pcb;
    return NULL;
}

static bool hashInsert(PCB *pcb) {
    if (hashFind(pcb->pid)) return false;
    HNode *n = malloc(sizeof(HNode));
    if (!n) { fprintf(stderr, "Out of memory\n"); exit(1); }
    int h = hashFn(pcb->pid);
    n->pcb = pcb;
    n->next = hashTable[h];
    hashTable[h] = n;
    return true;
}

static void hashFreeAll(void) {
    for (int i = 0; i < HASH_SIZE; i++) {
        HNode *n = hashTable[i];
        while (n) {
            HNode *t = n->next;
            free(n->pcb);
            free(n);
            n = t;
        }
        hashTable[i] = NULL;
    }
}

/* ---------------- Queue (linked list) ---------------- */
typedef struct QNode {
    PCB *pcb;
    struct QNode *next;
} QNode;

typedef struct {
    QNode *head, *tail;
    int size;
} Queue;

static void qInit(Queue *q) { q->head = q->tail = NULL; q->size = 0; }

static void enqueue(Queue *q, PCB *p) {
    QNode *n = malloc(sizeof(QNode));
    if (!n) { fprintf(stderr, "Out of memory\n"); exit(1); }
    n->pcb = p;
    n->next = NULL;
    if (q->tail) q->tail->next = n; else q->head = n;
    q->tail = n;
    q->size++;
}

static PCB *dequeue(Queue *q) {
    if (!q->head) return NULL;
    QNode *n = q->head;
    PCB *p = n->pcb;
    q->head = n->next;
    if (!q->head) q->tail = NULL;
    free(n);
    q->size--;
    return p;
}

static bool removeFromQueue(Queue *q, int pid) {
    QNode *prev = NULL, *cur = q->head;
    while (cur) {
        if (cur->pcb->pid == pid) {
            if (prev) prev->next = cur->next; else q->head = cur->next;
            if (cur == q->tail) q->tail = prev;
            free(cur);
            q->size--;
            return true;
        }
        prev = cur;
        cur = cur->next;
    }
    return false;
}

static void printQueue(const Queue *q) {
    if (!q->head) { printf("-"); return; }
    for (QNode *n = q->head; n; n = n->next)
        printf("%s%d", n == q->head ? "" : ",", n->pcb->pid);
}

/* ---------------- Kill events ---------------- */
typedef struct { int pid, time; bool applied; } KillEvent;
static KillEvent kills[MAX_KILLS];
static int killCount = 0;

/* ---------------- Globals ---------------- */
static Queue readyQ, waitingQ, terminatedQ;
static PCB  *running = NULL;
static int   totalProcesses = 0;
static int   terminatedCount = 0;
static int   clockTick = 0;
static bool  fastMode = false;

/* ---------------- Helpers ---------------- */
static void terminateProcess(PCB *p, int time, bool killed) {
    p->state = TERMINATED;
    p->killed = killed;
    p->completion_time = time;
    p->turnaround_time = time - 0;                       /* arrival = 0 */
    p->waiting_time = p->turnaround_time - p->executed;  /* time not on CPU */
    if (p->waiting_time < 0) p->waiting_time = 0;
    enqueue(&terminatedQ, p);
    terminatedCount++;
}

static void trim(char *s) {
    size_t len = strlen(s);
    while (len && isspace((unsigned char)s[len - 1])) s[--len] = '\0';
    char *start = s;
    while (*start && isspace((unsigned char)*start)) start++;
    if (start != s) memmove(s, start, strlen(start) + 1);
}

static bool equalsIgnoreCase(const char *a, const char *b) {
    while (*a && *b) {
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) return false;
        a++; b++;
    }
    return *a == *b;
}

/* strict integer parser: whole token must be a non-negative integer */
static bool parseInt(const char *s, int *out) {
    if (!s || !*s) return false;
    char *end;
    long v = strtol(s, &end, 10);
    if (*end != '\0' || v < 0 || v > 1000000) return false;
    *out = (int)v;
    return true;
}

/* ---------------- Input ---------------- */
static void readInput(void) {
    char line[LINE_LEN];
    int lineNo = 0;

    printf("Enter process details (<name> <pid> <burst> <io_start> <io_duration>)\n");
    printf("and kill events (KILL <pid> <time>). End with RUN or EOF (Ctrl+D).\n\n");

    while (fgets(line, sizeof(line), stdin)) {
        lineNo++;
        if (!strchr(line, '\n') && !feof(stdin)) {          /* overlong line */
            int c;
            while ((c = getchar()) != '\n' && c != EOF) ;
            fprintf(stderr, "Line %d: too long, ignored.\n", lineNo);
            continue;
        }
        trim(line);
        if (line[0] == '\0' || line[0] == '#') continue;

        char *tok[8];
        int n = 0;
        for (char *t = strtok(line, " \t\r\n"); t && n < 8; t = strtok(NULL, " \t\r\n"))
            tok[n++] = t;

        if (n == 1 && (equalsIgnoreCase(tok[0], "RUN") || equalsIgnoreCase(tok[0], "END")))
            break;

        /* ---- KILL event ---- */
        if (equalsIgnoreCase(tok[0], "KILL")) {
            int pid, t;
            if (n != 3 || !parseInt(tok[1], &pid) || !parseInt(tok[2], &t)) {
                fprintf(stderr, "Line %d: invalid KILL format. Use: KILL <pid> <time>\n", lineNo);
                continue;
            }
            if (killCount >= MAX_KILLS) {
                fprintf(stderr, "Line %d: too many kill events, ignored.\n", lineNo);
                continue;
            }
            kills[killCount++] = (KillEvent){pid, t, false};
            continue;
        }

        /* ---- Process line ---- */
        int pid, burst, ioStart, ioDur;
        if (n != 5 || !parseInt(tok[1], &pid) || !parseInt(tok[2], &burst) ||
            !parseInt(tok[3], &ioStart) || !parseInt(tok[4], &ioDur)) {
            fprintf(stderr, "Line %d: invalid process format. Use: <name> <pid> <burst> <io_start> <io_duration>\n", lineNo);
            continue;
        }
        if (strlen(tok[0]) >= NAME_LEN) {
            fprintf(stderr, "Line %d: process name too long.\n", lineNo);
            continue;
        }
        if (burst <= 0) {
            fprintf(stderr, "Line %d: burst time must be > 0.\n", lineNo);
            continue;
        }
        if (hashFind(pid)) {
            fprintf(stderr, "Line %d: duplicate PID %d, ignored.\n", lineNo, pid);
            continue;
        }
        /* I/O only valid if it starts strictly inside the burst and has duration */
        if (ioStart == 0 || ioDur == 0) {
            ioStart = ioDur = 0;
        } else if (ioStart >= burst) {
            fprintf(stderr, "Line %d: warning: io_start (%d) >= burst (%d) for PID %d; I/O ignored.\n",
                    lineNo, ioStart, burst, pid);
            ioStart = ioDur = 0;
        }

        PCB *p = calloc(1, sizeof(PCB));
        if (!p) { fprintf(stderr, "Out of memory\n"); exit(1); }
        strcpy(p->name, tok[0]);
        p->pid = pid;
        p->burst_time = burst;
        p->io_start = ioStart;
        p->io_duration = ioDur;
        p->state = READY;
        hashInsert(p);
        enqueue(&readyQ, p);       /* all arrive at time 0, FCFS = input order */
        totalProcesses++;
    }
}

/* ---------------- Scheduler ---------------- */
static void applyKills(void) {
    for (int i = 0; i < killCount; i++) {
        if (kills[i].applied || kills[i].time != clockTick) continue;
        kills[i].applied = true;

        PCB *p = hashFind(kills[i].pid);
        if (!p) {
            printf("[t=%d] KILL ignored: PID %d does not exist\n", clockTick, kills[i].pid);
            continue;
        }
        if (p->state == TERMINATED) {
            printf("[t=%d] KILL ignored: PID %d already terminated\n", clockTick, p->pid);
            continue;
        }
        if (running == p) running = NULL;
        removeFromQueue(&readyQ, p->pid);
        removeFromQueue(&waitingQ, p->pid);
        terminateProcess(p, clockTick, true);
        printf("[t=%d] KILL applied: %s (PID %d) terminated\n", clockTick, p->name, p->pid);
    }
}

static void tickWaitingQueue(void) {
    /* I/O of every waiting process progresses in parallel */
    int n = waitingQ.size;
    for (int i = 0; i < n; i++) {
        PCB *p = dequeue(&waitingQ);
        p->io_remaining--;
        p->io_done_time++;
        if (p->io_remaining <= 0) {
            p->state = READY;
            enqueue(&readyQ, p);
            printf("          I/O complete: %s (PID %d) -> Ready\n", p->name, p->pid);
        } else {
            enqueue(&waitingQ, p);
        }
    }
}

static void runScheduler(void) {
    printf("\n================ EXECUTION TIMELINE ================\n");

    while (terminatedCount < totalProcesses) {
        /* 1. kills at start of tick */
        applyKills();
        if (terminatedCount >= totalProcesses) break;

        /* 2. dispatch (FCFS) */
        if (!running && readyQ.head) {
            running = dequeue(&readyQ);
            running->state = RUNNING;
        }

        /* 3. log this tick */
        if (running)
            printf("[t=%d-%d] Running: %s (PID %d) cpu=%d/%d | Ready:[", clockTick, clockTick + 1,
                   running->name, running->pid, running->executed + 1, running->burst_time);
        else
            printf("[t=%d-%d] CPU IDLE | Ready:[", clockTick, clockTick + 1);
        printQueue(&readyQ);
        printf("] Waiting:[");
        printQueue(&waitingQ);
        printf("]\n");
        fflush(stdout);

        if (!fastMode) SLEEP_ONE_SEC();

        /* 4. end of tick: advance I/O of processes already waiting */
        tickWaitingQueue();

        /* 5. execute one CPU tick of running process */
        if (running) {
            PCB *p = running;
            p->executed++;
            if (p->executed >= p->burst_time) {
                terminateProcess(p, clockTick + 1, false);
                printf("          %s (PID %d) finished at t=%d\n", p->name, p->pid, clockTick + 1);
                running = NULL;
            } else if (p->io_start > 0 && !p->io_started && p->executed == p->io_start) {
                /* I/O starts at the end of this tick */
                p->io_started = true;
                p->io_remaining = p->io_duration;
                p->state = WAITING;
                enqueue(&waitingQ, p);
                printf("          %s (PID %d) starts I/O for %d units -> Waiting\n",
                       p->name, p->pid, p->io_duration);
                running = NULL;
            }
        }
        clockTick++;
    }
}

/* ---------------- Output ---------------- */
static void printResults(void) {
    printf("\n==================================== RESULTS ====================================\n");
    printf("%-6s %-14s %-12s %-9s %-11s %-13s %s\n",
           "PID", "Process Name", "Total Burst", "I/O Time", "Turnaround", "Waiting Time", "Status");
    printf("-----------------------------------------------------------------------------------\n");

    while (terminatedQ.head) {
        PCB *p = dequeue(&terminatedQ);
        char status[32];
        if (p->killed) snprintf(status, sizeof(status), "KILLED at %d", p->completion_time);
        else           snprintf(status, sizeof(status), "OK");
        printf("%-6d %-14s %-12d %-9d %-11d %-13d %s\n",
               p->pid, p->name, p->burst_time, p->io_done_time,
               p->turnaround_time, p->waiting_time, status);
    }
}

int main(int argc, char *argv[]) {
    for (int i = 1; i < argc; i++)
        if (strcmp(argv[i], "-f") == 0) fastMode = true;

    qInit(&readyQ);
    qInit(&waitingQ);
    qInit(&terminatedQ);

    readInput();

    if (totalProcesses == 0) {
        fprintf(stderr, "No valid processes entered. Exiting.\n");
        return 1;
    }

    runScheduler();
    printResults();

    hashFreeAll();
    return 0;
}