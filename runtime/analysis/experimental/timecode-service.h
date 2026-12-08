struct a7cr_timecode_state { unsigned updates; unsigned char parameters[20]; };
int a7cr_timecode_reply(struct a7cr_timecode_state *, const void *, unsigned, void *);
