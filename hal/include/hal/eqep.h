#ifndef _EQEP_H_
#define _EQEP_H_

enum eqepFunction{
  quadrature,
  pulse_dir,
  increase,
  decrease
};

#ifdef EQEP0_CTR0_DEV
  int eqep0_INIT(enum eqepFunction func);    // (re)configure and zero the count
  /* Like INIT, but if the counter is already running in 'func' it is left
   * alone, so the count survives a program restart (until the board resets).
   * Returns 1 = running count kept, 0 = configured + zeroed, -1 = error. */
  int eqep0_ATTACH(enum eqepFunction func);
  int eqep0_setCelling(long ceil);
  long eqep0_getCount();
  int  eqep0_setCount(long count);           // e.g. 0 to zero the counter

  void eqep0_disable();
  void eqep0_enable();
#endif

#endif
