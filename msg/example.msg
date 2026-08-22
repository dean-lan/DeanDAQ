# example message definition for the DeanDAQ bus
#
# syntax:  <type> <name>
#   types: rt_uint8_t, rt_int8_t, rt_uint16_t, rt_int16_t,
#          rt_uint32_t, rt_int32_t, rt_uint64_t, rt_int64_t,
#          float, rt_bool_t
# first field must be a timestamp (rt_uint64_t)
# multiple messages can be defined in one file (blank line separated)

uint64 timestamp
int32 value
