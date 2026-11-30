#ifndef _GPIO_H_
#define _GPIO_H_

/*
 * Simple libgpiod output pins, looked up by line name (e.g. "GPIO12"),
 * so no chip / offset numbers need to be hard-coded.
 * Check names with: gpioinfo | grep GPIO12
 */

struct gpiod_chip;
struct gpiod_line_request;

struct gpio_out {
  const char *name;
  struct gpiod_chip *chip;
  struct gpiod_line_request *req;
  unsigned int offset;
};

int  gpio_open(struct gpio_out *pin, const char *name, int initial);
void gpio_set(struct gpio_out *pin, int value);
void gpio_close(struct gpio_out *pin);

#endif
