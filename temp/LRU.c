#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TABLE_SIZE 2003

typedef struct Node {
    int key;
    char *data;
    struct Node *prev;
    struct Node *next;
} Node;

typedef struct Entry {
    int key;
    Node *node;
    struct Entry *next;  
} Entry;

typedef struct {
    int capacity;
    int size;
    Entry *table[TABLE_SIZE];
    Node *head;           
    Node *tail;           
} LRUCache;

static char *copyString(const char *s) {
    char *p = (char *)malloc(strlen(s) + 1);
    strcpy(p, s);
    return p;
}

static Node *newNode(int key, const char *data) {
    Node *n = (Node *)malloc(sizeof(Node));
    n->key = key;
    n->data = data ? copyString(data) : NULL;
    n->prev = n->next = NULL;
    return n;
}

static unsigned int hashKey(int key) {
    return ((unsigned int)key) % TABLE_SIZE;
}

static Node *mapFind(LRUCache *c, int key) {
    Entry *e = c->table[hashKey(key)];
    while (e) {
        if (e->key == key) return e->node;
        e = e->next;
    }
    return NULL;
}

static void mapInsert(LRUCache *c, int key, Node *node) {
    unsigned int idx = hashKey(key);
    Entry *e = (Entry *)malloc(sizeof(Entry));
    e->key = key;
    e->node = node;
    e->next = c->table[idx];
    c->table[idx] = e;
}

static void mapErase(LRUCache *c, int key) {
    unsigned int idx = hashKey(key);
    Entry *cur = c->table[idx], *prev = NULL;
    while (cur) {
        if (cur->key == key) {
            if (prev) prev->next = cur->next;
            else c->table[idx] = cur->next;
            free(cur);
            return;
        }
        prev = cur;
        cur = cur->next;
    }
}

static void removeNode(Node *node) {
    node->prev->next = node->next;
    node->next->prev = node->prev;
}

static void addToFront(LRUCache *c, Node *node) {
    node->next = c->head->next;
    node->prev = c->head;
    c->head->next->prev = node;
    c->head->next = node;
}

LRUCache *createCache(int capacity) {
    LRUCache *c = (LRUCache *)malloc(sizeof(LRUCache));
    c->capacity = capacity;
    c->size = 0;
    for (int i = 0; i < TABLE_SIZE; i++) c->table[i] = NULL;
    c->head = newNode(0, NULL);
    c->tail = newNode(0, NULL);
    c->head->next = c->tail;
    c->tail->prev = c->head;
    return c;
}

const char *get(LRUCache *c, int key) {
    Node *node = mapFind(c, key);
    if (!node) return NULL;
    removeNode(node);          
    addToFront(c, node);
    return node->data;
}

void put(LRUCache *c, int key, const char *value) {
    Node *node = mapFind(c, key);

    if (node) {                       
        free(node->data);
        node->data = copyString(value);
        removeNode(node);
        addToFront(c, node);
        return;
    }

    node = newNode(key, value);        
    addToFront(c, node);
    mapInsert(c, key, node);
    c->size++;

    if (c->size > c->capacity) {      
        Node *lru = c->tail->prev;
        removeNode(lru);
        mapErase(c, lru->key);
        free(lru->data);
        free(lru);
        c->size--;
    }
}

void destroyCache(LRUCache *c) {
    if (!c) return;
    Node *cur = c->head;
    while (cur) {
        Node *nxt = cur->next;
        free(cur->data);
        free(cur);
        cur = nxt;
    }
    for (int i = 0; i < TABLE_SIZE; i++) {
        Entry *e = c->table[i];
        while (e) {
            Entry *nxt = e->next;
            free(e);
            e = nxt;
        }
    }
    free(c);
}

void clearBuf(){
    int character;
    while((character = getchar())!='\n' && character!=EOF);
}
void readInt(int *value){
    int number;
    while(scanf(" %d", &number)!=1){
        clearBuf();
    }
    *value = number;
}
int main(void) {
    char cmd[32];
    LRUCache *cache = NULL;

    while (scanf("%31s", cmd) == 1) {
        if (strcmp(cmd, "exit") == 0) break;

        if (strcmp(cmd, "createCache") == 0) {
            int cap;
            readInt(&cap);
            destroyCache(cache);
            cache = createCache(cap);
        }
        else if (strcmp(cmd, "put") == 0) {
            int key;
            char value[1024];
            scanf("%d %1023s", &key, value);
            if (cache) put(cache, key, value);
        }
        else if (strcmp(cmd, "get") == 0) {
            int key;
            readInt(&key);
            if (cache) {
                const char *res = get(cache, key);
                printf("%s\n", res ? res : "NULL");
            }
        }
        else    
            clearBuf();
    }

    destroyCache(cache);
    return 0;
}

