#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "store.h"

/* ====================================================================
 * 全域狀態（只有這個檔案看得到，所以加 static）
 * ==================================================================== */
static Product *g_products = NULL;   /* 商品串列（依 ID 排序） */
static Cart    *g_carts    = NULL;   /* 開啟中的購物車 */

static int  g_has_promo = 0;         /* 目前有沒有促銷 */
static char g_promo_a[ID_LEN];       /* 促銷：A 的數量 >= N 時 */
static char g_promo_b[ID_LEN];       /* B 打 P% */
static int  g_promo_n = 0;
static int  g_promo_p = 0;

static int g_next_batch = 1;         /* 下一個批次 ID */
static int g_revenue  = 0;           /* 累計營收 */
static int g_cogs     = 0;           /* 累計銷貨成本 */
static int g_giftcost = 0;           /* 累計贈品成本 */

/* ====================================================================
 * 小工具函式
 * ==================================================================== */

/* 配置並清零記憶體；失敗就直接結束（作業保證不會發生，但還是要檢查） */
static void *xcalloc(size_t n, size_t size)
{
    void *p = calloc(n, size);
    if (p == NULL) exit(1);
    return p;
}

/* 去掉字串結尾的 \n 或 \r */
static void strip_newline(char *s)
{
    s[strcspn(s, "\r\n")] = '\0';
}

/* 安全地複製最多 n 個字元到 dst（dst 大小 size），補上 '\0' */
static void copy_n(char *dst, size_t size, const char *src, size_t n)
{
    if (n > size - 1) n = size - 1;
    memcpy(dst, src, n);
    dst[n] = '\0';
}

/* 用 ID 找商品；找不到回傳 NULL */
static Product *find_product(const char *id)
{
    Product *p;
    for (p = g_products; p != NULL; p = p->next)
        if (strcmp(p->id, id) == 0) return p;
    return NULL;
}

/*
 * 建立新商品並「依 ID 排序」插入串列。
 * 因為串列永遠是排序好的，之後 REPORT / SAVE / CHECKOUT 都直接走訪就是 ID 順序。
 * 這裡用「指標的指標」(pp) 技巧：pp 指向「前一個節點的 next 欄位」，
 * 這樣插在開頭和插在中間可以用同一段程式碼。
 */
static Product *insert_product(const char *id, const char *name, int price)
{
    Product *np = xcalloc(1, sizeof *np);
    Product **pp = &g_products;

    copy_n(np->id, sizeof np->id, id, strlen(id));
    copy_n(np->name, sizeof np->name, name, strlen(name));
    np->price = price;
    np->head = np->tail = NULL;

    while (*pp != NULL && strcmp((*pp)->id, id) < 0)   /* strcmp 就是 ASCII 順序 */
        pp = &(*pp)->next;
    np->next = *pp;
    *pp = np;
    return np;
}

/* 在商品的批次串列「尾端」加入一個批次（尾端 = 最新，所以維持 FIFO 順序） */
static void add_batch(Product *p, int batch_id, int qty, int cost)
{
    Batch *b = xcalloc(1, sizeof *b);
    b->id = batch_id;
    b->qty = qty;
    b->cost = cost;
    b->next = NULL;
    if (p->tail == NULL) p->head = b;   /* 原本沒有批次 */
    else p->tail->next = b;
    p->tail = b;
}

/* 商品目前總庫存 */
static int product_stock(const Product *p)
{
    int sum = 0;
    const Batch *b;
    for (b = p->head; b != NULL; b = b->next) sum += b->qty;
    return sum;
}

/*
 * FIFO 扣庫存：從最舊的批次開始拿，不夠再拿下一批。
 * 批次用完就立刻從串列移除並 free（附錄 B 的寫法）。
 * 回傳這次拿走的總成本 = Σ(拿的數量 × 該批單位成本)。
 * 呼叫前必須確定庫存足夠。
 */
static int take_fifo(Product *p, int qty)
{
    int cost = 0;
    while (qty > 0 && p->head != NULL) {
        Batch *b = p->head;
        int take = (b->qty < qty) ? b->qty : qty;
        cost += take * b->cost;
        b->qty -= take;
        qty -= take;
        if (b->qty == 0) {              /* 這批用完了：移除並釋放 */
            p->head = b->next;
            if (p->head == NULL) p->tail = NULL;   /* 它是唯一的批次，tail 也要歸 NULL */
            free(b);
        }
    }
    return cost;
}

/* 釋放一個購物車（含所有品項） */
static void free_cart(Cart *c)
{
    while (c->items != NULL) {
        CartItem *it = c->items;
        c->items = it->next;
        free(it);
    }
    free(c);
}

static Cart *find_cart(const char *id)
{
    Cart *c;
    for (c = g_carts; c != NULL; c = c->next)
        if (strcmp(c->id, id) == 0) return c;
    return NULL;
}

/* 把購物車從串列中移除並釋放（結帳後「無論成功失敗」都要呼叫） */
static void remove_cart(const char *id)
{
    Cart **pp = &g_carts;
    while (*pp != NULL) {
        if (strcmp((*pp)->id, id) == 0) {
            Cart *dead = *pp;
            *pp = dead->next;        /* 跳過它 */
            free_cart(dead);
            return;
        }
        pp = &(*pp)->next;
    }
}

static void free_all_carts(void)
{
    while (g_carts != NULL) {
        Cart *c = g_carts;
        g_carts = c->next;
        free_cart(c);
    }
}

/* 釋放所有商品：先釋放內層的批次，再釋放外層的商品（附錄 B） */
static void free_all_products(void)
{
    while (g_products != NULL) {
        Product *p = g_products;
        g_products = p->next;
        while (p->head != NULL) {
            Batch *b = p->head;
            p->head = b->next;
            free(b);
        }
        free(p);
    }
}

/* ====================================================================
 * 初始化 / 結束
 * ==================================================================== */
void store_init(void)
{
    g_products = NULL;
    g_carts = NULL;
    g_has_promo = 0;
    g_next_batch = 1;
    g_revenue = g_cogs = g_giftcost = 0;
}

void store_free_all(void)
{
    free_all_carts();
    free_all_products();
}

/* ====================================================================
 * IMPORT：匯入庫存檔
 * 每行格式： <pid>###<name>@@@<qty>&&&<unit_cost>
 * ==================================================================== */
void cmd_import(const char *file)
{
    FILE *fp = fopen(file, "r");
    char line[256];
    int count = 0;

    if (fp == NULL) {                     /* 打不開：印錯誤、不改任何資料 */
        printf("ERR FILE_OPEN\n");
        return;
    }

    while (fgets(line, sizeof line, fp) != NULL) {
        char pid[ID_LEN], name[NAME_LEN];
        char *p1, *p2, *p3;               /* 分別指向 ###、@@@、&&& */
        Product *prod;
        int qty, cost;

        strip_newline(line);              /* 最後一行可能沒有換行，這樣也安全 */

        /* 用 strstr 依序找三個分隔符號；名稱可能含空格，所以不能用 sscanf("%s") */
        p1 = strstr(line, "###");
        p2 = (p1 != NULL) ? strstr(p1 + 3, "@@@") : NULL;
        p3 = (p2 != NULL) ? strstr(p2 + 3, "&&&") : NULL;
        if (p1 == NULL || p2 == NULL || p3 == NULL) continue;   /* 格式不對就略過 */

        copy_n(pid, sizeof pid, line, (size_t)(p1 - line));      /* ### 之前 */
        copy_n(name, sizeof name, p1 + 3, (size_t)(p2 - (p1 + 3))); /* ### 與 @@@ 之間，原樣保留 */
        qty  = atoi(p2 + 3);              /* @@@ 之後 */
        cost = atoi(p3 + 3);              /* &&& 之後 */

        prod = find_product(pid);
        if (prod == NULL)                 /* 新商品：尚無價格 (-1) */
            prod = insert_product(pid, name, -1);

        add_batch(prod, g_next_batch++, qty, cost);   /* 每行都是獨立批次，不合併 */
        count++;
    }
    fclose(fp);
    printf("OK IMPORT %d\n", count);
}

/* ====================================================================
 * PRICE / PROMO / CART / ADD
 * ==================================================================== */
void cmd_price(const char *pid, int price)
{
    Product *p = find_product(pid);
    if (p == NULL) {
        printf("ERR NO_PRODUCT\n");
        return;
    }
    p->price = price;
    printf("OK PRICE %s %d\n", pid, price);
}

void cmd_promo(const char *a, int n, const char *b, int p)
{
    /* 新促銷直接覆蓋舊的 */
    copy_n(g_promo_a, sizeof g_promo_a, a, strlen(a));
    copy_n(g_promo_b, sizeof g_promo_b, b, strlen(b));
    g_promo_n = n;
    g_promo_p = p;
    g_has_promo = 1;
    printf("OK PROMO\n");
}

void cmd_cart(const char *cid)
{
    Cart *c = xcalloc(1, sizeof *c);
    copy_n(c->id, sizeof c->id, cid, strlen(cid));
    c->items = NULL;
    c->next = g_carts;                    /* 插在最前面即可，購物車順序不影響輸出 */
    g_carts = c;
    printf("OK CART %s\n", cid);
}

void cmd_add(const char *cid, const char *pid, int qty)
{
    Cart *c = find_cart(cid);
    CartItem **pp, *it;

    /* 檢查順序很重要：先檢查購物車，再檢查商品 */
    if (c == NULL) {
        printf("ERR NO_CART\n");
        return;
    }
    if (find_product(pid) == NULL) {
        printf("ERR NO_PRODUCT\n");
        return;
    }

    /* 在品項串列中依 pid 排序找位置（同樣用指標的指標技巧） */
    pp = &c->items;
    while (*pp != NULL && strcmp((*pp)->pid, pid) < 0)
        pp = &(*pp)->next;

    if (*pp != NULL && strcmp((*pp)->pid, pid) == 0) {
        (*pp)->qty += qty;                /* 已經有這個品項：數量累加 */
        it = *pp;
    } else {                              /* 沒有：新增一個品項 */
        it = xcalloc(1, sizeof *it);
        copy_n(it->pid, sizeof it->pid, pid, strlen(pid));
        it->qty = qty;
        it->pct = 100;
        it->next = *pp;
        *pp = it;
    }
    printf("OK ADD %s %s %d\n", cid, pid, it->qty);   /* 印的是累加後的總數量 */
}

/* ====================================================================
 * CHECKOUT
 * ==================================================================== */

/*
 * 真正的結帳流程（購物車一定存在）。
 * 分五步：檢查 → 計價 → 扣庫存 → 贈品 → 總計。
 * 重點：第 1 步「只檢查、不修改任何東西」，所以失敗時直接 return 就不會留下任何變動。
 */
static void do_checkout(Cart *cart)
{
    CartItem *it;
    int a_qty = 0;                        /* 購物車中促銷商品 A 的數量 */
    int total = 0, cost = 0;
    int gifts, given = 0, gift_cost = 0;

    /* ---- 第 1 步：檢查（品項已依 ID 排序，遇到第一個錯誤就停） ---- */
    for (it = cart->items; it != NULL; it = it->next) {
        Product *p = find_product(it->pid);
        if (p->price < 0) {               /* 先檢查有沒有價格 */
            printf("ERR NO_PRICE\n");
            return;
        }
        if (product_stock(p) < it->qty) { /* 再檢查庫存夠不夠 */
            printf("ERR INSUFFICIENT %s\n", it->pid);
            return;
        }
    }

    /* ---- 第 2 步：計價 ---- */
    if (g_has_promo) {
        for (it = cart->items; it != NULL; it = it->next)
            if (strcmp(it->pid, g_promo_a) == 0) a_qty = it->qty;
    }
    for (it = cart->items; it != NULL; it = it->next) {
        Product *p = find_product(it->pid);
        int pct = 100;
        /* 這行是 B，而且購物車裡 A 的數量 >= N，才打折 */
        if (g_has_promo && strcmp(it->pid, g_promo_b) == 0 && a_qty >= g_promo_n)
            pct = g_promo_p;
        it->pct = pct;
        /* 整數四捨五入：(price*qty*P + 50) / 100 */
        it->subtotal = (p->price * it->qty * pct + 50) / 100;
        total += it->subtotal;
    }

    /* ---- 第 3 步：FIFO 扣庫存，累計 COST ---- */
    for (it = cart->items; it != NULL; it = it->next)
        cost += take_fifo(find_product(it->pid), it->qty);

    /* ---- 印出收據的上半部（品項、TOTAL、COST） ---- */
    printf("RECEIPT %s\n", cart->id);
    for (it = cart->items; it != NULL; it = it->next) {
        Product *p = find_product(it->pid);
        if (it->pct < 100)
            printf("  %s x%d @%d *%d%% = %d\n", it->pid, it->qty, p->price, it->pct, it->subtotal);
        else
            printf("  %s x%d @%d = %d\n", it->pid, it->qty, p->price, it->subtotal);
    }
    printf("TOTAL %d\n", total);
    printf("COST %d\n", cost);

    /* ---- 第 4 步：贈品 ----
     * 每滿 1000 元一個；每個贈品都重新選一次，
     * 選「售價 − 最舊批次成本」最小者；相同時 ID 較小者（串列已排序，用 < 而非 <= 就會保留先出現的）。 */
    gifts = total / 1000;
    while (given < gifts) {
        Product *p, *best = NULL;
        int best_value = 0, gift_unit_cost;

        for (p = g_products; p != NULL; p = p->next) {
            if (p->price >= 0 && p->head != NULL) {       /* 要有價格而且有庫存 */
                int value = p->price - p->head->cost;
                if (best == NULL || value < best_value) {
                    best = p;
                    best_value = value;
                }
            }
        }
        if (best == NULL) break;          /* 沒有商品可選：停止發贈品 */

        gift_unit_cost = best->head->cost;                 /* 贈品成本 = 最舊批次的成本 */
        printf("GIFT %s @%d\n", best->id, gift_unit_cost);
        gift_cost += gift_unit_cost;
        take_fifo(best, 1);               /* 贈品也要扣 1 個庫存 */
        given++;
    }
    if (given == 0) printf("GIFT none\n");
    if (given < gifts) printf("GIFT_SHORT %d\n", gifts - given);

    /* ---- 第 5 步：總計 ---- */
    printf("PROFIT %d\n", total - cost - gift_cost);
    g_revenue += total;
    g_cogs += cost;
    g_giftcost += gift_cost;
}

void cmd_checkout(const char *cid)
{
    Cart *c = find_cart(cid);
    if (c == NULL) {
        printf("ERR NO_CART\n");
        return;
    }
    do_checkout(c);
    remove_cart(cid);                     /* 無論成功或失敗，購物車都要關閉 */
}

/* ====================================================================
 * QUERY / REPORT
 * ==================================================================== */
void cmd_query(const char *pid)
{
    Product *p = find_product(pid);
    Batch *b;

    if (p == NULL) {
        printf("ERR NO_PRODUCT\n");
        return;
    }
    printf("QUERY %s %s price=", p->id, p->name);
    if (p->price < 0) printf("none");
    else printf("%d", p->price);
    printf(" stock=%d\n", product_stock(p));

    for (b = p->head; b != NULL; b = b->next)             /* FIFO 順序：舊 → 新 */
        printf("  #%d qty=%d cost=%d\n", b->id, b->qty, b->cost);
}

void cmd_report(void)
{
    Product *p;
    printf("REPORT\n");
    for (p = g_products; p != NULL; p = p->next) {
        int stock = 0, value = 0;
        Batch *b;
        for (b = p->head; b != NULL; b = b->next) {
            stock += b->qty;
            value += b->qty * b->cost;
        }
        if (stock > 0)                                    /* 只列出有庫存的商品 */
            printf("  %s stock=%d value=%d\n", p->id, stock, value);
    }
    printf("REVENUE %d\n", g_revenue);
    printf("COGS %d\n", g_cogs);
    printf("GIFTCOST %d\n", g_giftcost);
    printf("PROFIT %d\n", g_revenue - g_cogs - g_giftcost);
}

/* ====================================================================
 * SAVE / LOAD（格式見作業附錄 A）
 * ==================================================================== */
void cmd_save(const char *file)
{
    FILE *fp = fopen(file, "w");          /* "w"：建立或覆寫 */
    Product *p;
    Batch *b;
    int product_count = 0, batch_count = 0;

    if (fp == NULL) {
        printf("ERR FILE_OPEN\n");
        return;
    }

    /* 先數商品數與批次數（標頭要先寫數量） */
    for (p = g_products; p != NULL; p = p->next) {
        product_count++;
        for (b = p->head; b != NULL; b = b->next) batch_count++;   /* 剩餘批次 qty 一定 > 0 */
    }

    fprintf(fp, "NEXT_BATCH %d\n", g_next_batch);

    fprintf(fp, "PRODUCTS %d\n", product_count);
    for (p = g_products; p != NULL; p = p->next) {
        fprintf(fp, "%s %d\n", p->id, p->price);            /* 沒價格時 price 就是 -1 */
        fprintf(fp, "%s\n", p->name);                       /* 名稱獨佔一行，空格原樣寫出 */
    }

    if (g_has_promo) {
        fprintf(fp, "PROMO 1\n");
        fprintf(fp, "%s %d %s %d\n", g_promo_a, g_promo_n, g_promo_b, g_promo_p);
    } else {
        fprintf(fp, "PROMO 0\n");
    }

    fprintf(fp, "TOTALS %d %d %d\n", g_revenue, g_cogs, g_giftcost);

    fprintf(fp, "BATCHES %d\n", batch_count);
    for (p = g_products; p != NULL; p = p->next)            /* 商品 ID 順序，商品內 FIFO 順序 */
        for (b = p->head; b != NULL; b = b->next)
            fprintf(fp, "%s %d %d %d\n", p->id, b->id, b->qty, b->cost);

    fclose(fp);
    printf("OK SAVE\n");
}

/* 讀一行並去掉換行；讀不到回傳 0 */
static int read_line(FILE *fp, char *buf, size_t size)
{
    if (fgets(buf, (int)size, fp) == NULL) return 0;
    strip_newline(buf);
    return 1;
}

void cmd_load(const char *file)
{
    FILE *fp = fopen(file, "r");
    char line[256];
    int n, i;

    if (fp == NULL) {                     /* 打不開：資料維持不變 */
        printf("ERR FILE_OPEN\n");
        return;
    }

    /* 檔案保證完整合法，所以確定能開之後就可以放心清掉舊資料 */
    free_all_carts();                     /* LOAD 成功會關閉所有購物車 */
    free_all_products();
    g_has_promo = 0;
    g_revenue = g_cogs = g_giftcost = 0;

    /* NEXT_BATCH：原樣還原，不要用剩餘批次去推算 */
    if (read_line(fp, line, sizeof line)) sscanf(line, "NEXT_BATCH %d", &g_next_batch);

    /* PRODUCTS：每個商品兩行 → 「ID 價格」與「名稱整行」 */
    n = 0;
    if (read_line(fp, line, sizeof line)) sscanf(line, "PRODUCTS %d", &n);
    for (i = 0; i < n; i++) {
        char pid[ID_LEN], name_line[256];
        int price = -1;
        if (!read_line(fp, line, sizeof line)) break;
        sscanf(line, "%15s %d", pid, &price);
        if (!read_line(fp, name_line, sizeof name_line)) break;   /* 整行讀入，空格都保留 */
        insert_product(pid, name_line, price);
    }

    /* PROMO：0 或 1 筆 */
    n = 0;
    if (read_line(fp, line, sizeof line)) sscanf(line, "PROMO %d", &n);
    if (n == 1 && read_line(fp, line, sizeof line)) {
        sscanf(line, "%15s %d %15s %d", g_promo_a, &g_promo_n, g_promo_b, &g_promo_p);
        g_has_promo = 1;
    }

    /* TOTALS */
    if (read_line(fp, line, sizeof line))
        sscanf(line, "TOTALS %d %d %d", &g_revenue, &g_cogs, &g_giftcost);

    /* BATCHES：檔案裡已經是「商品 ID 順序 + FIFO 順序」，照順序接到各商品尾端就會還原 */
    n = 0;
    if (read_line(fp, line, sizeof line)) sscanf(line, "BATCHES %d", &n);
    for (i = 0; i < n; i++) {
        char pid[ID_LEN];
        int bid, qty, cost;
        Product *p;
        if (!read_line(fp, line, sizeof line)) break;
        if (sscanf(line, "%15s %d %d %d", pid, &bid, &qty, &cost) != 4) continue;
        p = find_product(pid);
        if (p != NULL) add_batch(p, bid, qty, cost);   /* 保留原本的批次 ID，不動 g_next_batch */
    }

    fclose(fp);
    printf("OK LOAD\n");
}
