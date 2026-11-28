/* Trace de PC du code recompile : permet de comparer instruction par
   instruction avec la trace du materiel (loop_trace.txt). Sans V60_PCLOG le
   surcout est strictement nul. */
#ifndef PCLOG_H
#define PCLOG_H
#ifndef VR_JEU_TCC
#include <stdint.h>
#endif
#ifndef VR_IMPORT
#define VR_IMPORT
#endif
#ifdef V60_PCLOG
extern uint32_t *PCLOG; extern unsigned PCLOGN, PCLOGMAX;
extern uint32_t PCWATCH;                 /* adresse a surveiller (variable PCWATCH) */
void pcl_watch(uint32_t a);              /* imprime les registres a cette adresse */
extern int PCLOGRING;
extern uint32_t PCSTOP;                  /* adresse d arret (harnais d amorcage) */
void pcl_stop(void);
extern void (*PCHOOK)(uint32_t);         /* crochet par instruction (harnais) */
/* le crochet passe AVANT l enregistrement : une interruption prise juste
   avant l instruction a apparait dans la trace avant a, comme chez MAME */
#  define PCL(a) do { if (PCHOOK) PCHOOK(a); \
                      if (PCLOGN < PCLOGMAX) PCLOG[PCLOGN++] = (a); \
                      else if (PCLOGRING) { PCLOG[PCLOGN % PCLOGMAX] = (a); PCLOGN++; } \
                      if ((a) == PCWATCH) pcl_watch(a); \
                      if ((a) == PCSTOP) pcl_stop(); } while (0)
void pclog_init(unsigned max);
void pclog_dump(const char *nom);
#elif defined(V60_PCJEU)
/* executable de jeu : seul le dernier PC est retenu (le modele d interruptions
   reconnait les boucles d attente a leur adresse), plus un point de guet */
extern VR_IMPORT uint32_t V60_PC;
void vr_pc_guet(uint32_t a);
#  define PCL(a) do { V60_PC = (a); if ((a) == 0xFE10D9u || (a) == 0xFE11FFu) vr_pc_guet(a); } while (0)
#else
#  define PCL(a) ((void)0)
#endif
#endif
