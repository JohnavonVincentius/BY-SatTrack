#define _DEFAULT_SOURCE     // cfmakeraw

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <termios.h>
#include <unistd.h>

#include <hal/uart.h>

static speed_t to_speed(int baud) {
  switch (baud) {
  case 4800:   return B4800;
  case 9600:   return B9600;
  case 19200:  return B19200;
  case 38400:  return B38400;
  case 57600:  return B57600;
  case 115200: return B115200;
  case 230400: return B230400;
  default:     return 0;
  }
}

int uart_open(const char *dev, int baud) {
  speed_t sp = to_speed(baud);
  if (!sp) { fprintf(stderr, "uart: unsupported baud %d\n", baud); return -1; }

  int fd = open(dev, O_RDWR | O_NOCTTY | O_NONBLOCK | O_CLOEXEC);
  if (fd < 0) { perror(dev); return -1; }

  struct termios t;
  if (tcgetattr(fd, &t) < 0) { perror(dev); close(fd); return -1; }
  cfmakeraw(&t);                       // 8 data bits, no parity, no echo / line editing
  t.c_cflag |= CLOCAL | CREAD;
  t.c_cflag &= ~(CSTOPB | CRTSCTS);    // 1 stop bit, no hardware flow control
  t.c_cc[VMIN] = 0;
  t.c_cc[VTIME] = 0;
  cfsetispeed(&t, sp);
  cfsetospeed(&t, sp);
  if (tcsetattr(fd, TCSANOW, &t) < 0) { perror(dev); close(fd); return -1; }
  tcflush(fd, TCIFLUSH);               // drop anything received before we were ready
  return fd;
}

int uart_read(int fd, void *buf, int len, int timeout_ms) {
  struct pollfd p = { .fd = fd, .events = POLLIN };
  int rc;
  while ((rc = poll(&p, 1, timeout_ms)) < 0 && errno == EINTR) {}
  if (rc < 0) return -1;
  if (rc == 0) return 0;
  ssize_t n = read(fd, buf, (size_t)len);
  if (n < 0) return (errno == EAGAIN || errno == EINTR) ? 0 : -1;
  return (int)n;
}

int uart_write(int fd, const void *buf, int len) {
  ssize_t n = write(fd, buf, (size_t)len);
  return n < 0 ? -1 : (int)n;
}

void uart_close(int fd) {
  if (fd >= 0) close(fd);
}
