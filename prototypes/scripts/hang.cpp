#include <csignal>
#include <unistd.h>
#include <sys/time.h>
static void h(int){ write(2,"HANG\n",5); _exit(2); }
int main(){ signal(SIGPROF,h); itimerval t{}; t.it_value.tv_sec=1; setitimer(ITIMER_PROF,&t,nullptr); for(volatile long i=0;;++i); }
