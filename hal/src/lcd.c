#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>

#include <linux/i2c-dev.h>

#include <hal/lcd.h>

/* PCF8574 -> HD44780 bit mapping */
#define PIN_RS  0x01
#define PIN_EN  0x04
#define PIN_BL  0x08

/* HD44780 commands */
#define CMD_CLEAR        0x01
#define CMD_ENTRY_INC    0x06
#define CMD_DISPLAY_ON   0x0C
#define CMD_FUNC_4BIT_2L 0x28
#define CMD_DDRAM        0x80

static const uint8_t row_addr[LCD_ROWS] = { 0x00, 0x40 };

static int fd = -1;
static atomic_int backlight = PIN_BL;
static atomic_int running;
static pthread_t thread;

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static char frame[LCD_ROWS][LCD_COLS];   // wanted contents (guarded by lock)
static char shown[LCD_ROWS][LCD_COLS];   // what the panel shows (thread only)

static void sleep_us(long us) {
  struct timespec t = { us / 1000000, (us % 1000000) * 1000 };
  while (nanosleep(&t, &t) == -1 && errno == EINTR) {}
}

/* One byte = two nibbles, each latched by an EN high->low pulse. The PCF8574
 * outputs each I2C byte in turn, so all four go in one transfer; at 100 kHz
 * every byte takes ~90 us, which covers the EN width and the 37 us exec time. */
static int send_byte(uint8_t val, uint8_t mode) {
  uint8_t bl = (uint8_t)atomic_load(&backlight);
  uint8_t hi = (val & 0xF0) | mode | bl;
  uint8_t lo = (uint8_t)((val << 4) & 0xF0) | mode | bl;
  uint8_t buf[4] = { hi | PIN_EN, hi, lo | PIN_EN, lo };
  return write(fd, buf, sizeof buf) == (ssize_t)sizeof buf ? 0 : -1;
}

static int send_nibble(uint8_t nib) {   // init only: upper 4 bits, RS=0
  uint8_t b = (nib & 0xF0) | (uint8_t)atomic_load(&backlight);
  uint8_t buf[2] = { b | PIN_EN, b };
  return write(fd, buf, sizeof buf) == (ssize_t)sizeof buf ? 0 : -1;
}

static int cmd(uint8_t c)  { return send_byte(c, 0); }
static int data(uint8_t d) { return send_byte(d, PIN_RS); }

/* Write only the runs of characters that changed since the last refresh. */
static void refresh(void) {
  char want[LCD_ROWS][LCD_COLS];
  pthread_mutex_lock(&lock);
  memcpy(want, frame, sizeof want);
  pthread_mutex_unlock(&lock);

  for (int r = 0; r < LCD_ROWS; r++) {
    int cursor = -1;
    for (int c = 0; c < LCD_COLS; c++) {
      if (want[r][c] == shown[r][c]) continue;
      if (cursor != c && cmd(CMD_DDRAM | (row_addr[r] + c)) < 0) return;
      if (data((uint8_t)want[r][c]) < 0) return;
      shown[r][c] = want[r][c];
      cursor = c + 1;
    }
  }
}

static void *lcd_thread(void *arg) {
  (void)arg;
  while (atomic_load(&running)) {
    refresh();
    sleep_us(1000000 / LCD_REFRESH_HZ);
  }
  return NULL;
}

int lcd_init(const char *bus, int addr) {
  fd = open(bus, O_RDWR);
  if (fd < 0) { fprintf(stderr, "lcd: open %s: %s\n", bus, strerror(errno)); return -1; }
  if (ioctl(fd, I2C_SLAVE, addr) < 0) {
    fprintf(stderr, "lcd: address 0x%02x: %s\n", addr, strerror(errno));
    goto fail;
  }

  /* HD44780 4-bit init by instruction (datasheet fig. 24) */
  sleep_us(50000);
  if (send_nibble(0x30) < 0) {
    fprintf(stderr, "lcd: no ACK at 0x%02x on %s\n", addr, bus);
    goto fail;
  }
  sleep_us(4500);
  send_nibble(0x30);  sleep_us(4500);
  send_nibble(0x30);  sleep_us(150);
  send_nibble(0x20);  sleep_us(150);   // now in 4-bit mode
  cmd(CMD_FUNC_4BIT_2L);
  cmd(CMD_DISPLAY_ON);
  cmd(CMD_ENTRY_INC);
  if (cmd(CMD_CLEAR) < 0) goto fail;
  sleep_us(2000);

  memset(frame, ' ', sizeof frame);
  memset(shown, ' ', sizeof shown);

  atomic_store(&running, 1);
  if (pthread_create(&thread, NULL, lcd_thread, NULL) != 0) goto fail;
  return 0;

fail:
  close(fd);
  fd = -1;
  return -1;
}

void lcd_setLine(int row, const char *text) {
  if (row < 0 || row >= LCD_ROWS) return;
  char line[LCD_COLS];
  size_t n = strnlen(text, LCD_COLS);
  memset(line, ' ', sizeof line);
  memcpy(line, text, n);
  pthread_mutex_lock(&lock);
  memcpy(frame[row], line, sizeof line);
  pthread_mutex_unlock(&lock);
}

void lcd_clear(void) {
  pthread_mutex_lock(&lock);
  memset(frame, ' ', sizeof frame);
  pthread_mutex_unlock(&lock);
}

void lcd_backlight(int on) {
  atomic_store(&backlight, on ? PIN_BL : 0);
  if (fd >= 0) {   // backlight bit only changes on the next write: push one now
    uint8_t b = (uint8_t)atomic_load(&backlight);
    if (write(fd, &b, 1) != 1) {}
  }
}

void lcd_cleanup(void) {
  if (fd < 0) return;
  if (atomic_exchange(&running, 0)) pthread_join(thread, NULL);
  refresh();   // show the final frame
  close(fd);
  fd = -1;
}
