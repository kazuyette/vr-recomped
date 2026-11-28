/* Virtua Racing, recompile pour PC : carte de communication Model 1
 * (837-8842), pour le jeu a deux en reseau.
 *
 * Transcription en C de la simulation de MAME (sega/m1comm.cpp, Ariane
 * Fugmann, licence BSD-3, mode M1COMM_SIMULATION) : la carte n est pas
 * emulee au niveau de son Z80, on reproduit ce qu elle fait de la memoire
 * partagee. Cote V60 : B00000-B00FFF memoire partagee (4 Ko, octet i =
 * partage[i]), B01000 CN (bit 0 : carte active), B01002 FG. A chaque
 * balayage, une trame de 0x1C4 octets par borne circule sur un anneau TCP :
 * on ecoute sur un port local (entree) et on se connecte a la borne
 * suivante (sortie), exactement comme MAME (-comm_localport,
 * -comm_remotehost, -comm_remoteport) : une borne PC peut donc jouer contre
 * MAME. A deux bornes, l anneau est simplement A -> B -> A.
 *
 * Mode SIMPLE (par defaut, vr_reseau_mode = 0) : a deux bornes, l anneau
 * A -> B -> A tient dans UNE connexion TCP dans les deux sens. Le maitre
 * ecoute son port (TCP et UDP) ; l esclave diffuse "VRCHERCHE" sur le
 * reseau local toutes les ~0,5 s, le maitre lui repond "VRLIEN1 <port>",
 * et l esclave s y connecte. Rien a saisir sur un reseau local ; par Internet,
 * l esclave donne l adresse du maitre, et seul le maitre ouvre un port.
 * Mode ANNEAU (vr_reseau_mode = 1) : l anneau de MAME, pour jouer contre
 * MAME. */
#include "vr.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#  include <winsock2.h>
#  include <ws2tcpip.h>
#  include <ws2ipdef.h>
   typedef SOCKET sock_t;
#  define SOCK_NUL INVALID_SOCKET
#  define fermer closesocket
static int non_bloquant(sock_t s){ u_long o = 1; return ioctlsocket(s, FIONBIO, &o); }
static int en_cours(void){ int e = WSAGetLastError(); return e == WSAEWOULDBLOCK || e == WSAEINPROGRESS || e == WSAEALREADY; }
#else
#  include <sys/socket.h>
#  include <netinet/in.h>
#  include <netinet/tcp.h>
#  include <arpa/inet.h>
#  include <netdb.h>
#  include <fcntl.h>
#  include <unistd.h>
#  include <errno.h>
#  include <time.h>
#  include <ifaddrs.h>
#  include <net/if.h>
   typedef int sock_t;
#  define SOCK_NUL (-1)
#  define fermer close
static int non_bloquant(sock_t s){ return fcntl(s, F_SETFL, fcntl(s, F_GETFL, 0) | O_NONBLOCK); }
static int en_cours(void){ return errno == EWOULDBLOCK || errno == EAGAIN || errno == EINPROGRESS || errno == EALREADY; }
#endif

/* ------------------------------------------------ configuration */
int  vr_reseau_actif;                      /* 0 : pas de carte (jeu seul) */
int  vr_reseau_port_local = 15112;
char vr_reseau_hote[128] = "";             /* simple : vide = recherche du maitre sur le reseau local */
int  vr_reseau_mode = 0;                   /* 0 simple (une connexion), 1 anneau MAME */
int  vr_reseau_port_distant = 15112;
int  vr_reseau_synchro = 1;                /* comm_framesync : l esclave attend le maitre */
int  vr_reseau_avance = 2;                 /* mode simple : balayages du maitre en vol (2 = 1.2.x ; plus = Wi-Fi) */
char vr_reseau_etat[128] = "reseau inactif";
unsigned vr_reseau_manques, vr_reseau_doubles, vr_reseau_recues;       /* mesure de fluidite */

/* ------------------------------------------------ carte */
static uint8_t PARTAGE[0x1000];
static uint8_t SYN, ZFG, CN, FG;
static uint8_t TAMPON[0x200];
static uint8_t LIEN_ACTIF, LIEN_VIVANT, LIEN_ID, LIEN_NB;
static uint16_t LIEN_MINUTEUR;
static int EN_VOL;                          /* maitre, mode simple : synchros 0xFC pas encore revenues */

static sock_t ECOUTE = SOCK_NUL, ENTREE = SOCK_NUL, SORTIE = SOCK_NUL, BALISE = SOCK_NUL;
static char HOTE_TROUVE[64]; static int PORT_TROUVE; static unsigned BALISE_N;
static int sortie_connectee;
static int reseau_pret;

static void reseau_init(void){
    if (reseau_pret) return;
#ifdef _WIN32
    WSADATA w; WSAStartup(MAKEWORD(2, 2), &w);
#endif
    reseau_pret = 1;
}
static void tout_fermer(void){
    if (SORTIE == ENTREE) SORTIE = SOCK_NUL;          /* mode simple : une seule connexion */
    if (ENTREE != SOCK_NUL){ fermer(ENTREE); ENTREE = SOCK_NUL; }
    if (SORTIE != SOCK_NUL){ fermer(SORTIE); SORTIE = SOCK_NUL; }
    if (BALISE != SOCK_NUL){ fermer(BALISE); BALISE = SOCK_NUL; }
    sortie_connectee = 0;
}
/* entree : on accepte UNE connexion sur le port local */
static void ouvrir_entree(void){
    if (ENTREE != SOCK_NUL) return;
    if (ECOUTE == SOCK_NUL){
        ECOUTE = socket(AF_INET, SOCK_STREAM, 0);
        if (ECOUTE == SOCK_NUL) return;
        int un = 1; setsockopt(ECOUTE, SOL_SOCKET, SO_REUSEADDR, (const char *)&un, sizeof un);
        struct sockaddr_in a; memset(&a, 0, sizeof a);
        a.sin_family = AF_INET; a.sin_port = htons((unsigned short)vr_reseau_port_local); a.sin_addr.s_addr = htonl(INADDR_ANY);
        if (bind(ECOUTE, (struct sockaddr *)&a, sizeof a) || listen(ECOUTE, 1)){
            snprintf(vr_reseau_etat, sizeof vr_reseau_etat, "port %d indisponible", vr_reseau_port_local);
            fermer(ECOUTE); ECOUTE = SOCK_NUL; return;
        }
        non_bloquant(ECOUTE);
    }
    sock_t s = accept(ECOUTE, 0, 0);
    if (s != SOCK_NUL){
        int un = 1; setsockopt(s, IPPROTO_TCP, TCP_NODELAY, (const char *)&un, sizeof un);
        non_bloquant(s); ENTREE = s;
    }
}
/* sortie : connexion (non bloquante) a la borne suivante */
static void ouvrir_sortie_vers(const char *hote, int port_d){
    if (SORTIE == SOCK_NUL){
        struct addrinfo h, *r = 0; memset(&h, 0, sizeof h);
        h.ai_family = AF_INET; h.ai_socktype = SOCK_STREAM;
        char port[16]; snprintf(port, sizeof port, "%d", port_d);
        if (getaddrinfo(hote, port, &h, &r) || !r) return;
        SORTIE = socket(AF_INET, SOCK_STREAM, 0);
        if (SORTIE == SOCK_NUL){ freeaddrinfo(r); return; }
        int un = 1; setsockopt(SORTIE, IPPROTO_TCP, TCP_NODELAY, (const char *)&un, sizeof un);
        non_bloquant(SORTIE);
        if (connect(SORTIE, r->ai_addr, (int)r->ai_addrlen) == 0) sortie_connectee = 1;
        else if (!en_cours()){ fermer(SORTIE); SORTIE = SOCK_NUL; }
        freeaddrinfo(r);
        return;
    }
    if (!sortie_connectee){
        fd_set w, e; FD_ZERO(&w); FD_ZERO(&e); FD_SET(SORTIE, &w); FD_SET(SORTIE, &e);
        struct timeval t = { 0, 0 };
        if (select((int)SORTIE + 1, 0, &w, &e, &t) > 0){
            int err = 0; socklen_t l = sizeof err;
            getsockopt(SORTIE, SOL_SOCKET, SO_ERROR, (char *)&err, &l);
            if (!err && FD_ISSET(SORTIE, &w)) sortie_connectee = 1;
            else { fermer(SORTIE); SORTIE = SOCK_NUL; }      /* on reessaiera */
        }
    }
}
static void ouvrir_sortie(void){ ouvrir_sortie_vers(vr_reseau_hote, vr_reseau_port_distant); }

/* ------------------------------------------------ mode simple */
/* adresses de diffusion de chaque reseau local (+ 255.255.255.255 et la
   boucle locale, pour deux jeux sur le meme PC) */
static int diffusions(uint32_t *t, int max){
    int n = 0;
    t[n++] = htonl(INADDR_BROADCAST);
    if (!getenv("VRSANSBOUCLE")) t[n++] = htonl(INADDR_LOOPBACK);     /* essai : prouver la diffusion */
#ifdef _WIN32
    sock_t s = socket(AF_INET, SOCK_DGRAM, 0);
    if (s != SOCK_NUL){
        INTERFACE_INFO l[32]; DWORD o = 0;
        if (!WSAIoctl(s, SIO_GET_INTERFACE_LIST, 0, 0, l, sizeof l, &o, 0, 0))
            for (int i = 0; i < (int)(o / sizeof l[0]) && n < max; i++){
                u_long f = l[i].iiFlags;
                if (!(f & IFF_UP) || (f & IFF_LOOPBACK) || !(f & IFF_BROADCAST)) continue;
                uint32_t a = l[i].iiAddress.AddressIn.sin_addr.s_addr, m = l[i].iiNetmask.AddressIn.sin_addr.s_addr;
                t[n++] = a | ~m;
            }
        fermer(s);
    }
#else
    struct ifaddrs *ia = 0;
    if (!getifaddrs(&ia)){
        for (struct ifaddrs *i = ia; i && n < max; i = i->ifa_next){
            if (!i->ifa_addr || i->ifa_addr->sa_family != AF_INET || !(i->ifa_flags & IFF_UP) || (i->ifa_flags & IFF_LOOPBACK)) continue;
            if (!(i->ifa_flags & IFF_BROADCAST) || !i->ifa_broadaddr) continue;
            t[n++] = ((struct sockaddr_in *)i->ifa_broadaddr)->sin_addr.s_addr;
        }
        freeifaddrs(ia);
    }
#endif
    return n;
}
/* adresse de ce PC sur le reseau local (pour l afficher au joueur) */
void vr_reseau_adresse_locale(char *t, int n){
    reseau_init();
    snprintf(t, (size_t)n, "?");
    sock_t s = socket(AF_INET, SOCK_DGRAM, 0); if (s == SOCK_NUL) return;
    struct sockaddr_in a; memset(&a, 0, sizeof a);
    a.sin_family = AF_INET; a.sin_port = htons(9); a.sin_addr.s_addr = inet_addr("192.0.2.1");   /* rien n est envoye */
    if (!connect(s, (struct sockaddr *)&a, sizeof a)){
        struct sockaddr_in m; socklen_t l = sizeof m;
        if (!getsockname(s, (struct sockaddr *)&m, &l)) snprintf(t, (size_t)n, "%s", inet_ntoa(m.sin_addr));
    }
    fermer(s);
}
static int hote_auto(void){ return !vr_reseau_hote[0] || !strcmp(vr_reseau_hote, "auto"); }
/* envoie m a chaque adresse de diffusion (et a la boucle locale), port p */
static void diffuser(const char *m, int p){
    uint32_t d[40]; int nd = diffusions(d, 40);
    for (int i = 0; i < nd; i++){
        struct sockaddr_in a; memset(&a, 0, sizeof a);
        a.sin_family = AF_INET; a.sin_port = htons((unsigned short)p); a.sin_addr.s_addr = d[i];
        sendto(BALISE, m, (int)strlen(m), 0, (struct sockaddr *)&a, sizeof a);
    }
}
/* etablit la connexion unique ; ENTREE = SORTIE quand c est fait.
   Decouverte : l ESCLAVE pose la question ("VRCHERCHE", diffusee sur le
   reseau local vers le port du maitre) et le MAITRE, qui ecoute ce port en
   UDP, repond directement "VRLIEN1 <port>". L esclave n a ainsi besoin
   d aucune regle d entree dans son pare-feu : la reponse a sa question et
   sa connexion TCP sortante sont autorisees d office. (v1 : le maitre
   diffusait et l esclave ecoutait -> bloque par le pare-feu de l esclave,
   premier test de kazuyette sur deux PC.) */
static void simple_connecter(int maitre){
    if (ENTREE != SOCK_NUL && sortie_connectee) return;
    char b[64]; struct sockaddr_in de; socklen_t l; int n, p;
    if (maitre){
        ouvrir_entree();
        if (ENTREE != SOCK_NUL){
            SORTIE = ENTREE; sortie_connectee = 1;
            if (BALISE != SOCK_NUL){ fermer(BALISE); BALISE = SOCK_NUL; }
            return;
        }
        if (ECOUTE == SOCK_NUL) return;                    /* port indisponible (etat deja ecrit) */
        snprintf(vr_reseau_etat, sizeof vr_reseau_etat, "ma\356tre : attente de la borne 2 (port %d)", vr_reseau_port_local);
        if (BALISE == SOCK_NUL){
            BALISE = socket(AF_INET, SOCK_DGRAM, 0); if (BALISE == SOCK_NUL) return;
            int un = 1; setsockopt(BALISE, SOL_SOCKET, SO_BROADCAST, (const char *)&un, sizeof un);
            struct sockaddr_in a; memset(&a, 0, sizeof a);
            a.sin_family = AF_INET; a.sin_port = htons((unsigned short)vr_reseau_port_local); a.sin_addr.s_addr = htonl(INADDR_ANY);
            if (bind(BALISE, (struct sockaddr *)&a, sizeof a)){ fermer(BALISE); BALISE = SOCK_NUL; return; }   /* reessai a la trame suivante */
            non_bloquant(BALISE);
        }
        l = sizeof de;
        while ((n = (int)recvfrom(BALISE, b, sizeof b - 1, 0, (struct sockaddr *)&de, &l)) > 0){
            b[n] = 0;
            if (!strncmp(b, "VRCHERCHE", 9)){
                char r[32]; snprintf(r, sizeof r, "VRLIEN1 %d", vr_reseau_port_local);
                sendto(BALISE, r, (int)strlen(r), 0, (struct sockaddr *)&de, sizeof de);
            }
            l = sizeof de;
        }
        return;
    }
    /* esclave */
    const char *hote = vr_reseau_hote; int port = vr_reseau_port_local;
    if (hote_auto()){
        if (!HOTE_TROUVE[0]){
            if (BALISE == SOCK_NUL){
                BALISE = socket(AF_INET, SOCK_DGRAM, 0); if (BALISE == SOCK_NUL) return;
                int un = 1; setsockopt(BALISE, SOL_SOCKET, SO_BROADCAST, (const char *)&un, sizeof un);
                struct sockaddr_in a; memset(&a, 0, sizeof a);          /* port quelconque */
                a.sin_family = AF_INET; a.sin_addr.s_addr = htonl(INADDR_ANY);
                bind(BALISE, (struct sockaddr *)&a, sizeof a);
                non_bloquant(BALISE);
            }
            snprintf(vr_reseau_etat, sizeof vr_reseau_etat, "esclave : recherche du ma\356tre (port %d)", vr_reseau_port_local);
            if (BALISE_N++ % 30 == 0) diffuser("VRCHERCHE", vr_reseau_port_local);
            l = sizeof de;
            while ((n = (int)recvfrom(BALISE, b, sizeof b - 1, 0, (struct sockaddr *)&de, &l)) > 0){
                b[n] = 0; l = sizeof de;
                if (sscanf(b, "VRLIEN1 %d", &p) == 1 && p > 0 && p < 65536){
                    snprintf(HOTE_TROUVE, sizeof HOTE_TROUVE, "%s", inet_ntoa(de.sin_addr)); PORT_TROUVE = p; break;
                }
            }
            if (!HOTE_TROUVE[0]) return;
            fermer(BALISE); BALISE = SOCK_NUL;
        }
        hote = HOTE_TROUVE; port = PORT_TROUVE;
    }
    snprintf(vr_reseau_etat, sizeof vr_reseau_etat, "esclave : connexion \340 %s:%d", hote, port);
    ouvrir_sortie_vers(hote, port);
    if (sortie_connectee) ENTREE = SORTIE;
}
static void lien_perdu(void){
    if (LIEN_VIVANT == 1){
        LIEN_VIVANT = 2; LIEN_MINUTEUR = 0; PARTAGE[0] = 0xFF;
        snprintf(vr_reseau_etat, sizeof vr_reseau_etat, "liaison perdue");
        tout_fermer();
    }
}
/* lit une trame complete (taille octets) ; 0 si rien de disponible */
static int lire_trame(int taille){
    if (ENTREE == SOCK_NUL) return 0;
    int n = (int)recv(ENTREE, (char *)TAMPON, taille, 0);
    if (n == 0){ lien_perdu(); return 0; }
    if (n < 0){ if (!en_cours()) lien_perdu(); return 0; }
    while (n < taille){                              /* trame partielle : on attend la suite */
        int k = (int)recv(ENTREE, (char *)TAMPON + n, taille - n, 0);
        if (k == 0 || (k < 0 && !en_cours())){ lien_perdu(); return 0; }
        if (k > 0) n += k;
    }
    return n;
}
/* Les envois d un balayage sont groupes et partent en un seul segment
   (vider_envois) : sur le Wi-Fi, 3 ou 4 petits envois separes arrivaient
   parfois dans des balayages differents -> la voiture de l autre sautait. */
/* ESSAI seulement : VRRETARD=ms[:gigue] retarde chaque envoi (reseau lent
   ou Wi-Fi simule). File de paquets dates, partis quand leur heure vient. */
static double ms_maintenant(void);
static int RETARD = -1; static double GIGUE;
typedef struct { double quand; int n; uint8_t o[0x800]; } paquet_retard;
static paquet_retard FILE_R[256]; static int FR_DEBUT, FR_FIN;
static int retard_actif(void){
    if (RETARD < 0){ const char *e = getenv("VRRETARD"); RETARD = 0;
        if (e){ double a = 0, b = 0; sscanf(e, "%lf:%lf", &a, &b); RETARD = (int)a; GIGUE = b; } }
    return RETARD > 0;
}
static int envoyer_brut(const uint8_t *o, int nb){
    int n = 0;
    while (n < nb){
        int k = (int)send(SORTIE, (const char *)o + n, nb - n, 0);
        if (k > 0) n += k; else if (k < 0 && en_cours()) continue; else return 0;
    }
    return 1;
}
static void retard_pousser(void){
    double t = ms_maintenant();
    while (FR_DEBUT != FR_FIN && FILE_R[FR_DEBUT].quand <= t){
        if (SORTIE != SOCK_NUL) envoyer_brut(FILE_R[FR_DEBUT].o, FILE_R[FR_DEBUT].n);
        FR_DEBUT = (FR_DEBUT + 1) & 255;
    }
}
static void retard_ajouter(const uint8_t *o, int nb){
    static double dernier;
    double q = ms_maintenant() + RETARD + GIGUE * ((double)rand() / RAND_MAX);
    if (q < dernier) q = dernier;                 /* TCP : l ordre est garde */
    dernier = q;
    while (nb > 0){
        int k = nb > 0x800 ? 0x800 : nb;
        paquet_retard *p = &FILE_R[FR_FIN]; p->quand = q; p->n = k; memcpy(p->o, o, (size_t)k);
        FR_FIN = (FR_FIN + 1) & 255; o += k; nb -= k;
    }
}
static uint8_t ENVOI[0x2000]; static int ENVOI_N;
static void vider_envois(void){
    if (SORTIE == SOCK_NUL || !sortie_connectee){ ENVOI_N = 0; return; }
    if (retard_actif()){ retard_ajouter(ENVOI, ENVOI_N); ENVOI_N = 0; retard_pousser(); return; }
    int n = 0;
    while (n < ENVOI_N){
        int k = (int)send(SORTIE, (const char *)ENVOI + n, ENVOI_N - n, 0);
        if (k > 0) n += k;
        else if (k < 0 && en_cours()) continue;
        else { ENVOI_N = 0; lien_perdu(); return; }
    }
    ENVOI_N = 0;
}
static void envoyer_trame(int taille){
    if (SORTIE == SOCK_NUL || !sortie_connectee) return;
    if (ENVOI_N + taille > (int)sizeof ENVOI) vider_envois();
    memcpy(ENVOI + ENVOI_N, TAMPON, (size_t)taille); ENVOI_N += taille;
}
/* horloge en millisecondes et attente de donnees (select) */
static double ms_maintenant(void){
#ifdef _WIN32
    static LARGE_INTEGER f; LARGE_INTEGER t;
    if (!f.QuadPart) QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&t); return (double)t.QuadPart * 1000.0 / (double)f.QuadPart;
#else
    struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000.0 + t.tv_nsec / 1e6;
#endif
}
static void attendre_entree(double ms){
    if (ENTREE == SOCK_NUL || ms <= 0) return;
    if (retard_actif()){ retard_pousser(); if (ms > 1.0) ms = 1.0; }
    fd_set r; FD_ZERO(&r); FD_SET(ENTREE, &r);
    struct timeval t = { 0, (long)(ms * 1000.0) };
    select((int)ENTREE + 1, &r, 0, 0, &t);
}
static void envoyer_donnees(uint8_t type, int debut, int taille_trame, int taille){
    TAMPON[0] = type;
    for (int i = 0; i < taille_trame; i++) TAMPON[1 + i] = PARTAGE[debut + i];
    envoyer_trame(taille);
}

/* m1comm_device::comm_tick, appele a chaque balayage */
void vr_reseau_trame(void){
    if (!vr_reseau_actif || LIEN_ACTIF != 1) return;
    reseau_init();
    if (retard_actif()) retard_pousser();
    const int debut = 0x10, taille_trame = 0x1C4, taille = taille_trame + 1;
    int maitre = PARTAGE[1] == 1, esclave = PARTAGE[1] == 2;
    if (LIEN_VIVANT == 2){ PARTAGE[0] = 0xFF; return; }
    if (LIEN_VIVANT == 0){
        PARTAGE[0] = 0x05;
        if (vr_reseau_mode == 0) simple_connecter(maitre);
        else {
            ouvrir_entree(); ouvrir_sortie();
            snprintf(vr_reseau_etat, sizeof vr_reseau_etat, "attente de l autre borne (%s%s)",
                     ENTREE != SOCK_NUL ? "entree ok" : "entree...", sortie_connectee ? ", sortie ok" : ", sortie...");
        }
        if (vr_reseau_mode == 0 && ENTREE != SOCK_NUL && sortie_connectee)
            snprintf(vr_reseau_etat, sizeof vr_reseau_etat, "connect\351, synchronisation\205");
        if (ENTREE != SOCK_NUL && sortie_connectee){
            int n = lire_trame(taille);
            while (n > 0){
                int idx = TAMPON[0];
                if (idx == 0xFF){
                    if (maitre){ LIEN_ID = 1; LIEN_NB = TAMPON[1]; LIEN_MINUTEUR = 0; }
                    else { if (esclave){ TAMPON[1]++; LIEN_ID = TAMPON[1]; } envoyer_trame(taille); }
                } else if (idx == 0xFE){
                    if (!maitre){ LIEN_NB = TAMPON[1]; envoyer_trame(taille); }
                    LIEN_VIVANT = 1; ZFG = 1;
                    PARTAGE[0] = 1; PARTAGE[2] = LIEN_ID; PARTAGE[3] = LIEN_NB;
                }
                n = LIEN_VIVANT == 0 ? lire_trame(taille) : 0;
            }
            if (maitre && LIEN_VIVANT == 0){
                if (LIEN_MINUTEUR == 1){ TAMPON[0] = 0xFF; TAMPON[1] = 1; envoyer_trame(taille); }
                else if (LIEN_MINUTEUR == 0){
                    TAMPON[0] = 0xFE; TAMPON[1] = LIEN_NB; envoyer_trame(taille);
                    LIEN_VIVANT = 1; ZFG = 1;
                    PARTAGE[0] = 1; PARTAGE[2] = LIEN_ID; PARTAGE[3] = LIEN_NB;
                }
                else LIEN_MINUTEUR--;
            }
        }
        if (LIEN_VIVANT == 1)
            snprintf(vr_reseau_etat, sizeof vr_reseau_etat, "relie : borne %d sur %d", LIEN_ID, LIEN_NB);
    }
    if (LIEN_VIVANT == 1){
        /* mode simple (2 bornes, une connexion) : on ne renvoie pas a l autre
           ce qu il a lui-meme emis, on traite UN balayage de l autre a la
           fois, et l esclave renvoie la synchro 0xFC APRES ses donnees : quand
           le maitre recoit son 0xFC, les donnees de l esclave sont deja la. */
        int simple = vr_reseau_mode == 0, fc_recu = 0, recus = 0, lire = 1;
        /* maitre, mode simple : deux balayages en vol. Le maitre n attend que
           le retour de la synchro d IL Y A DEUX balayages (~35 ms pour faire
           l aller-retour) : un a-coup du Wi-Fi ne bloque ni ne fait sauter
           la voiture ; l autre borne est vue avec un balayage de retard. */
        /* maitre : balayages en vol. Mode simple : 2 (1.2.x) ou vr_reseau_avance. Anneau (1.3.8) : au moins le nombre
           de bornes + 3 (la synchro 0xFC fait le tour, un balayage par borne au plus, plus de quoi encaisser les a-coups
           du Wi-Fi) : avant, chaque balayage attendait un tour complet de l anneau (3 bornes en Wi-Fi : plus de
           16,7 ms -> saccades des le depart ; essai vr_tete, 3 bornes, VRRETARD=10:4 : 32,6 -> 6,8 ms par balayage) */
        if (maitre){
            int av = vr_reseau_avance < 1 ? 1 : vr_reseau_avance;
            if (!simple && av < LIEN_NB + 3) av = LIEN_NB + 3;
            if (simple){ lire = EN_VOL >= av; LIEN_MINUTEUR = (uint16_t)lire; }
            else LIEN_MINUTEUR = (uint16_t)(EN_VOL >= av);    /* lit toujours (et fait suivre), n attend qu au-dela */
        }
        double limite = ms_maintenant() + 250.0;     /* synchro : au plus 1/4 s */
        if (lire) do {
            int n = lire_trame(taille);
            while (n > 0){
                int idx = TAMPON[0];
                if (idx > 0 && idx <= LIEN_NB){
                    if (idx != LIEN_ID){
                        int o = debut + idx * taille_trame;
                        for (int j = 0; j < taille_trame && o + j < 0x1000; j++) PARTAGE[o + j] = TAMPON[1 + j];
                        if (!simple) envoyer_trame(taille);
                        recus++; vr_reseau_recues++;
                    }
                } else if (idx == 0xFC){
                    LIEN_MINUTEUR = 0;
                    if (maitre && EN_VOL > 0) EN_VOL--;
                    if (!maitre){ if (simple) fc_recu = 1; else envoyer_trame(taille); }
                    break;            /* une synchro par balayage : les suivantes attendent (tampon pour les a-coups) */
                } else if (idx == 0xFD){
                    if (!maitre){
                        for (int j = 0; j < 0x0A; j++) PARTAGE[0x06 + j] = TAMPON[1 + j];
                        if (!simple) envoyer_trame(taille);
                    }
                }
                n = lire_trame(taille);
            }
            /* synchro : chacun attend le balayage de l autre. Attente reelle
               (select, horloge en ms) : l ancien Sleep(0) x 2500 ne durait
               qu une ou deux millisecondes sous Windows -> sur le Wi-Fi le
               jeu repartait sans les donnees de l autre, puis en recevait
               deux d un coup : la voiture de l autre sautait. */
            if (LIEN_MINUTEUR == 1){
                vider_envois();
                double reste = limite - ms_maintenant();
                if (reste <= 0){ LIEN_MINUTEUR = 0; break; }
                attendre_entree(reste < 5.0 ? reste : 5.0);
            }
        } while (LIEN_MINUTEUR == 1 && LIEN_VIVANT == 1);
        LIEN_MINUTEUR = (uint16_t)(vr_reseau_synchro ? 1 : 0);
        /* mesure : balayages sans donnees de l autre / avec plusieurs */
        { static int avait; if (avait){ if (!recus) vr_reseau_manques++; else if (recus > 1) vr_reseau_doubles++; } avait = recus > 0 || avait; }
        if (LIEN_ID != 0){
            if (PARTAGE[4] != 0){
                envoyer_donnees(LIEN_ID, debut, taille_trame, taille);
                int o = debut + LIEN_ID * taille_trame;
                for (int j = 0; j < taille_trame && o + j < 0x1000; j++) PARTAGE[o + j] = TAMPON[1 + j];
            }
            if (maitre){
                envoyer_donnees(0xFD, 0x06, 0x0A, taille);
                TAMPON[0] = 0xFC; TAMPON[1] = 1; envoyer_trame(taille);
                EN_VOL++;
            }
        }
        if (fc_recu){ TAMPON[0] = 0xFC; TAMPON[1] = 1; envoyer_trame(taille); }   /* echo, apres nos donnees */
        PARTAGE[5] = 0;
    }
    vider_envois();
}

/* ------------------------------------------------ bus du V60 */
int vr_reseau_lire(uint32_t a, uint8_t *v){
    if (a >= 0xB00000u && a < 0xB01000u){ *v = PARTAGE[a - 0xB00000u]; return 1; }
    if (a == 0xB01000u){ *v = (uint8_t)(CN | 0xFE); return 1; }
    if (a == 0xB01002u){ *v = (uint8_t)(FG | ((~ZFG & 1) << 7) | 0x7E); return 1; }
    if (a >= 0xB01000u && a < 0xB01004u){ *v = 0xFF; return 1; }
    return 0;
}
void vr_reseau_ecrire(uint32_t a, uint8_t v){
    if (a >= 0xB00000u && a < 0xB01000u){ PARTAGE[a - 0xB00000u] = v; return; }
    if (a == 0xB01000u){
        CN = v & 1;
        if (!CN){ LIEN_ACTIF = 0; ZFG = 0; }
        else { LIEN_ACTIF = 1; LIEN_ID = 0; LIEN_VIVANT = 0; LIEN_NB = 0; LIEN_MINUTEUR = 0xE8; EN_VOL = 0; }   /* 58 i/s x 4 s */
        return;
    }
    if (a == 0xB01002u){ if (CN) FG = v & 1; return; }
}
void vr_reseau_fermer(void){ tout_fermer(); if (ECOUTE != SOCK_NUL){ fermer(ECOUTE); ECOUTE = SOCK_NUL; } }
