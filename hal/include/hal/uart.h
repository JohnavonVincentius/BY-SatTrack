#ifndef _UART_H_
#define _UART_H_

/*
 * Serial port (e.g. UART0_DEV in hal/devconf.h): raw 8N1, no flow control.
 * Supported baud rates: 4800 .. 230400.
 */

int  uart_open(const char *dev, int baud);                     // returns fd, -1 on error
int  uart_read(int fd, void *buf, int len, int timeout_ms);    // bytes read, 0 = timeout, -1 = error
int  uart_write(int fd, const void *buf, int len);             // bytes written, -1 = error
void uart_close(int fd);

#endif
