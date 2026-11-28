#include "v60hal.h"
uint8_t  MEM[MEMSZ];
uint32_t R[32];
wlog_t   WLOG[1u<<20];
uint32_t WLOGN = 0;
uint8_t FCY=0, FOV=0, FS=0, FZ=0;
uint32_t PSWCTL=0;
uint32_t TKCW=0;   /* mot de controle de tache : mode d arrondi de cvt.sw */

#include <stdlib.h>
void v60_brk(void)  { fprintf(stderr, "v60_brk: exception logicielle non implementee\n"); abort(); }
void v60_brkv(void) { fprintf(stderr, "v60_brkv: exception logicielle non implementee\n"); abort(); }
void v60_halt(void) { fprintf(stderr, "v60_halt: arret processeur non implemente\n"); abort(); }
