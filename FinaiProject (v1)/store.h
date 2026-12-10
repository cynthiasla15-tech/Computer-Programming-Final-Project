/*
 *
 * 整體資料關係（全部是 malloc 出來的鏈結串列）：
 *
 *   g_products ──> Product(A) ──> Product(B) ──> ...        （依商品 ID 由小到大排序）
 *                    │              │
 *                    head           head
 *                    ↓              ↓
 *                  Batch#1        Batch#3                    （同一商品內：舊 → 新，FIFO）
 *                    ↓              ↓
 *                  Batch#2        NULL
 *
 *   g_carts ──> Cart(C1) ──> Cart(C2) ──> ...                （開啟中的購物車）
 *                  │
 *                  items
 *                  ↓
 *               CartItem(A) ──> CartItem(B) ──> ...          （依商品 ID 由小到大排序）
 */
#ifndef STORE_H
#define STORE_H

#define ID_LEN   16   
#define NAME_LEN 32  

/* 一個進貨批次。用完 (qty == 0) 就會被 free 掉。 */
typedef struct Batch {
    int id;              /* 全系統共用的批次編號 */
    int qty;             /* 該批次「剩下」的數量 */
    int cost;            /* 該批次的單位成本 */
    struct Batch *next;  /* 下一個（比較新的）批次 */
} Batch;

/* 一個商品。 */
typedef struct Product {
    char id[ID_LEN];
    char name[NAME_LEN]; /* 原樣保留，包含前後空格 */
    int price;           /* 售價；-1 代表尚未定價 */
    Batch *head;         /* 最舊的批次（扣庫存從這裡開始） */
    Batch *tail;         /* 最新的批次（IMPORT 從這裡接上去） */
    struct Product *next;
} Product;

/* 購物車內的一個品項。 */
typedef struct CartItem {
    char pid[ID_LEN];
    int qty;             /* 多次 ADD 會累加 */
    int subtotal;        /* 結帳時才算出來 */
    int pct;             /* 結帳時套用的折扣百分比（100 = 無折扣） */
    struct CartItem *next;
} CartItem;

/* 一台購物車。 */
typedef struct Cart {
    char id[ID_LEN];
    CartItem *items;
    struct Cart *next;
} Cart;

/* ---- 初始化 / 結束 ---- */
void store_init(void);       /* 程式開始時呼叫：全部歸零 */
void store_free_all(void);   /* QUIT 時呼叫：釋放所有記憶體 */

/* ---- 對應各個命令；每個函式自己負責印出結果（成功或 ERR） ---- */
void cmd_import(const char *file);
void cmd_price(const char *pid, int price);
void cmd_promo(const char *a, int n, const char *b, int p);
void cmd_cart(const char *cid);
void cmd_add(const char *cid, const char *pid, int qty);
void cmd_checkout(const char *cid);
void cmd_query(const char *pid);
void cmd_report(void);
void cmd_save(const char *file);
void cmd_load(const char *file);

#endif
