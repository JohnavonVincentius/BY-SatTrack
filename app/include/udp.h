#ifndef _UDP_H_
#define _UDP_H_

/*
 * UDP control / status interface for the Node.js web server.
 *
 * Listens on UDP_BIND_ADDR:UDP_PORT (ProjConf.h). One text command per
 * datagram (case-insensitive, space separated); one plain-text reply per
 * datagram, sent back to the sender. The same commands work in the sattrack
 * console ("help" lists them, see cmd.c).
 *
 *   subscribe / unsubscribe     STATUS every UDP_PUSH_MS for UDP_SUB_TIMEOUT_S
 *                               (re-send to keep it going)
 *   status                      STATUS reply (below)
 *   sensor                      SENSOR reply: raw sensors + ProjConf.h calibration
 *   target <az> <el>            go to az/el; stops tracking
 *   jog <daz> <del>             move the target by daz / del deg; stops tracking
 *   az_zero                     brake, then call this AZ 0 (steps + encoder = 0)
 *   park | stop | manual
 *   track gpredict | track off | track tle <sat> [file]
 *   help
 *
 * Reply format: the first line is the type, the rest are key=value lines.
 *   OK
 *   ERR <message>
 *   STATUS / SENSOR, then key=value lines
 *   HELP, then one line per command
 *
 * STATUS keys (0/1 for flags; sat_* only while a satellite is loaded, pass_*
 * while a pass is known, track_error only if there is one):
 *   time mode(hold|manual|auto) az el tgt_az tgt_el az_speed el_speed
 *   at_target az_limit el_limit el_fault
 *   az_steps az_step_deg az_enc_ok az_count az_count_deg el_steps el_volts el_deg
 *   joy_ok joy_x joy_y joy_x_v joy_y_v
 *   track(off|gpredict|tle) gp_connected gp_az gp_el
 *   sat_name sat_norad sat_tle_age sat_az sat_el sat_range sat_rate sat_visible
 *   pass_aos pass_tca pass_los pass_max_el pass_aos_az track_error
 *   gs_lat gs_lon gs_alt gs_src(gps|config)       ground station in use
 *   gps(none|nodata|nofix|fix) gps_sats
 *   gps_clock_err gps_clock_sets                  board - GPS time (s), times set
 *
 * No authentication: keep UDP_BIND_ADDR at 127.0.0.1 unless the network is trusted.
 */

int  udp_init(void);       // bind the socket; 0 on success
int  udp_start(void);
void udp_shutdown(void);


#endif
