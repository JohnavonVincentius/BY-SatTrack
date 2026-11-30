#include <errno.h>
#include <gpiod.h>
#include <stdio.h>
#include <string.h>

#include <hal/gpio.h>

#define GPIO_MAX_CHIPS 8

static struct gpiod_line_request *request_output(struct gpiod_chip *chip,
                                                 unsigned int offset, int initial) {
  struct gpiod_line_settings *s = gpiod_line_settings_new();
  gpiod_line_settings_set_direction(s, GPIOD_LINE_DIRECTION_OUTPUT);
  gpiod_line_settings_set_output_value(s, initial ? GPIOD_LINE_VALUE_ACTIVE
                                                  : GPIOD_LINE_VALUE_INACTIVE);
  struct gpiod_line_config *c = gpiod_line_config_new();
  gpiod_line_config_add_line_settings(c, &offset, 1, s);

  struct gpiod_request_config *rc = gpiod_request_config_new();
  gpiod_request_config_set_consumer(rc, "sattrack");

  struct gpiod_line_request *req = gpiod_chip_request_lines(chip, rc, c);

  gpiod_request_config_free(rc);
  gpiod_line_config_free(c);
  gpiod_line_settings_free(s);
  return req;
}

int gpio_open(struct gpio_out *pin, const char *name, int initial) {
  memset(pin, 0, sizeof *pin);
  pin->name = name;

  for (int i = 0; i < GPIO_MAX_CHIPS; i++) {
    char path[32];
    snprintf(path, sizeof path, "/dev/gpiochip%d", i);
    struct gpiod_chip *chip = gpiod_chip_open(path);
    if (!chip) continue;

    int off = gpiod_chip_get_line_offset_from_name(chip, name);
    if (off < 0) { gpiod_chip_close(chip); continue; }

    pin->req = request_output(chip, (unsigned int)off, initial);
    if (!pin->req) {
      fprintf(stderr, "gpio: %s (%s line %d) request failed: %s (pin busy / used by an overlay?)\n",
              name, path, off, strerror(errno));
      gpiod_chip_close(chip);
      return -1;
    }
    pin->chip = chip;
    pin->offset = (unsigned int)off;
    return 0;
  }

  fprintf(stderr, "gpio: line \"%s\" not found (check: gpioinfo | grep %s)\n", name, name);
  return -1;
}

void gpio_set(struct gpio_out *pin, int value) {
  if (!pin->req) return;
  gpiod_line_request_set_value(pin->req, pin->offset,
                               value ? GPIOD_LINE_VALUE_ACTIVE : GPIOD_LINE_VALUE_INACTIVE);
}

void gpio_close(struct gpio_out *pin) {
  if (pin->req)  gpiod_line_request_release(pin->req);
  if (pin->chip) gpiod_chip_close(pin->chip);
  pin->req = NULL;
  pin->chip = NULL;
}
