#include <csignal>
#include <unistd.h>
static void h(int){ write(2,"STALL\n",6); _exit(2); }
int main(){ signal(SIGALRM,h); alarm(1); pause(); }
