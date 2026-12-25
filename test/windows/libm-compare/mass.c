/* Compares the functions of compat/win32/glibc-math with the libm of this
   system on random values; see README.md.  Usage: mass seconds fma|base

   This file is part of Gforth and in the public domain. */

#define _GNU_SOURCE
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <pthread.h>
#include <time.h>
#define X(n) double gf_##n(double);
X(sin)X(cos)X(tan)X(exp)X(expm1)X(log1p)X(atan)X(asin)X(acos)X(sinh)X(tanh)X(atanh)X(log)X(log10)
double __exp10(double),__ieee754_cosh(double),__asinh(double),__ieee754_acosh(double),gf_pow(double,double),gf_atan2(double,double);void gf_sincos(double,double*,double*);
static double as(double x){double s,c;sincos(x,&s,&c);return s;} static double ac(double x){double s,c;sincos(x,&s,&c);return c;}
static double bs(double x){double s,c;gf_sincos(x,&s,&c);return s;} static double bc(double x){double s,c;gf_sincos(x,&s,&c);return c;}
extern int use_fma;
typedef double(*F1)(double);
static struct{const char*n;F1 a,b;double lo,hi;int emin,emax;}T[]={
{"sin",sin,gf_sin,-200,200,-30,1023},{"cos",cos,gf_cos,-200,200,-30,1023},{"tan",tan,gf_tan,-200,200,-30,1023},{"sincos.s",as,bs,-200,200,-30,1023},{"sincos.c",ac,bc,-200,200,-30,1023},
{"exp",exp,gf_exp,-745,710,-56,9},{"expm1",expm1,gf_expm1,-40,710,-56,9},{"log1p",log1p,gf_log1p,-1,50,-54,1023},{"atan",atan,gf_atan,-20,20,-30,70},
{"asin",asin,gf_asin,-1,1,-30,-1},{"acos",acos,gf_acos,-1,1,-60,-1},{"sinh",sinh,gf_sinh,-30,30,-30,9},{"tanh",tanh,gf_tanh,-23,23,-56,5},{"atanh",atanh,gf_atanh,-1,1,-60,-1},
{"log",log,gf_log,0,3,-1022,1023},{"log(1+-)",log,gf_log,.93,1.07,-3,0},{"log10",log10,gf_log10,0,100,-1022,1023},{"exp10",exp10,__exp10,-324,309,-56,8},{"cosh",cosh,__ieee754_cosh,-30,30,-30,9},{"asinh",asinh,__asinh,-50,50,-60,1023},{"acosh",acosh,__ieee754_acosh,1,50,0,1023},{"pow",0,0,0,0,0,0},{"atan2",0,0,0,0,0,0}};
enum{N=sizeof T/sizeof*T,NT=12}; static int secs; static long cnt[NT][N],bad[NT][N]; static double ex[N][3];
static uint64_t U(double d){uint64_t u;memcpy(&u,&d,8);return u;}
static void*run(void*v){long t=(long)v;uint64_t s=0x9E3779B97F4A7C15ull*(t+1)^time(0);
#define R (s^=s<<13,s^=s>>7,s^=s<<17)
#define Q ((R>>11)*0x1p-53)
 time_t e=time(0)+secs; while(time(0)<e)for(int k=0;k<N;k++)for(int i=0;i<20000;i++){double x,y=0,a,b;
  if(k<N-2){int r=i&1; if(r)x=T[k].lo+Q*(T[k].hi-T[k].lo);else{x=ldexp(1+Q,T[k].emin+(int)(R%(T[k].emax-T[k].emin+1)));if(T[k].lo<0&&(T[k].lo!=-1||T[k].hi==1)&&(R&1024))x=-x;}
   a=T[k].a(x);b=T[k].b(x);}
  else if(k==N-2){x=i&1?Q*20:ldexp(1+Q,(int)(R%40)-20);y=(Q-.5)*(i&2?40:4);a=pow(x,y);b=gf_pow(x,y);}
  else{x=(Q-.5)*20;y=i&1?(Q-.5)*20:ldexp(Q-.5,(int)(R%60)-30);a=atan2(x,y);b=gf_atan2(x,y);}
  cnt[t][k]++; if(U(a)!=U(b)&&!(a!=a&&b!=b)){bad[t][k]++;ex[k][0]=x;ex[k][1]=y;ex[k][2]=(double)(int64_t)(U(a)-U(b));}}
 return 0;}
int main(int c,char**v){secs=atoi(v[1]);use_fma=v[2][0]=='f';int fail=0;pthread_t p[NT];for(long i=0;i<NT;i++)pthread_create(p+i,0,run,(void*)i);for(int i=0;i<NT;i++)pthread_join(p[i],0);
 for(int k=0;k<N;k++){long n=0,b=0;for(int i=0;i<NT;i++)n+=cnt[i][k],b+=bad[i][k];printf("%-9s %10ld compared, %ld differ",T[k].n,n,b);if(b)fail=1,printf("  e.g. %a %a (%+g)",ex[k][0],ex[k][1],ex[k][2]);puts("");}
 return fail;}
