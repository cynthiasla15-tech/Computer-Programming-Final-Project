#include <stdio.h>
#include <string.h>
#include "store.h"

int main(void)
{
    char line[256];                      

    store_init();

    while (fgets(line, sizeof line, stdin) != NULL) {
        char cmd[32], a[256], b[256];     /* a、b 暫存字串引數（ID 或檔名） */
        int x, y;                         /* 暫存整數引數 */

        line[strcspn(line, "\r\n")] = '\0';           /* 去掉換行 */
        if (sscanf(line, "%31s", cmd) != 1) continue; /* 空行跳過 */

        if (strcmp(cmd, "IMPORT") == 0) {
            if (sscanf(line, "%*s %255s", a) == 1) cmd_import(a);
        } else if (strcmp(cmd, "PRICE") == 0) {
            if (sscanf(line, "%*s %255s %d", a, &x) == 2) cmd_price(a, x);
        } else if (strcmp(cmd, "PROMO") == 0) {
            /* PROMO <A> <N> <B> <P>：兩個字串、兩個整數 */
            if (sscanf(line, "%*s %255s %d %255s %d", a, &x, b, &y) == 4) cmd_promo(a, x, b, y);
        } else if (strcmp(cmd, "CART") == 0) {
            if (sscanf(line, "%*s %255s", a) == 1) cmd_cart(a);
        } else if (strcmp(cmd, "ADD") == 0) {
            if (sscanf(line, "%*s %255s %255s %d", a, b, &x) == 3) cmd_add(a, b, x);
        } else if (strcmp(cmd, "CHECKOUT") == 0) {
            if (sscanf(line, "%*s %255s", a) == 1) cmd_checkout(a);
        } else if (strcmp(cmd, "QUERY") == 0) {
            if (sscanf(line, "%*s %255s", a) == 1) cmd_query(a);
        } else if (strcmp(cmd, "REPORT") == 0) {
            cmd_report();
        } else if (strcmp(cmd, "SAVE") == 0) {
            if (sscanf(line, "%*s %255s", a) == 1) cmd_save(a);
        } else if (strcmp(cmd, "LOAD") == 0) {
            if (sscanf(line, "%*s %255s", a) == 1) cmd_load(a);
        } else if (strcmp(cmd, "QUIT") == 0) {
            store_free_all();             /* 釋放所有動態記憶體 */
            printf("BYE\n");
            return 0;                     
        }
    }

    store_free_all();                     /* 保險：萬一沒有 QUIT 也不會洩漏 */
    return 0;
}
