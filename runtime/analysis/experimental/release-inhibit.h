struct a7cr_release_state { unsigned inhibit_mask, updates, active_release; };
int a7cr_release_reply(struct a7cr_release_state *, const void *, unsigned, void *);
