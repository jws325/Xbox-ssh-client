#include "hid_keys.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

static XsshKeyEvent seen[64];
static int num;
static void accept(void *ctx,XsshKeyEvent ev){(void)ctx;if(num<64)seen[num++]=ev;}
static void check(int pred,const char *msg){if(!pred){fprintf(stderr,"FAIL: %s\n",msg);exit(1);}}
static void report(XsshHidKeys *h,unsigned char modifiers,unsigned char key,unsigned ms){
    unsigned char r[8]={modifiers,0,key,0,0,0,0,0};
    xssh_hid_keys_report(h,r,ms,accept,NULL);
}
int main(void){
    XsshHidKeys h; xssh_hid_keys_reset(&h);
    report(&h,0x03,0x16,0); /* Ctrl+Shift+S */
    check(num==1 && seen[0].kind==XSSH_KEY_SYNTH_TOGGLE,"USB Ctrl+Shift+S toggle");
    xssh_hid_keys_tick(&h,900,accept,NULL);
    check(num==1,"held synth toggle must not repeat");
    xssh_hid_keys_set_synth_mode(&h,1);
    report(&h,0,0,1);
    num=0;
    report(&h,0,0x04,2); /* A = C */
    check(num==1 && seen[0].kind==XSSH_KEY_SYNTH_DOWN && seen[0].byte==0,"C keydown");
    xssh_hid_keys_tick(&h,1000,accept,NULL);
    check(num==1,"held note never auto-repeats");
    report(&h,0,0,1010);
    check(num==2 && seen[1].kind==XSSH_KEY_SYNTH_UP && seen[1].byte==0,"C keyup");
    report(&h,0,0x1a,1020); /* W = C# */
    check(num==3 && seen[2].kind==XSSH_KEY_SYNTH_DOWN && seen[2].byte==1,"C# keydown");
    report(&h,0,0,1030);
    check(num==4 && seen[3].kind==XSSH_KEY_SYNTH_UP && seen[3].byte==1,"C# keyup");
    /* Pitch-wheel keys must emit one press/release, never keyboard repeats. */
    report(&h,0,0x2f,1031); /* [ = down two semitones */
    check(seen[num-1].kind==XSSH_KEY_SYNTH_BEND_DOWN && seen[num-1].byte==1,"[ bend press");
    int bend_count=num;
    xssh_hid_keys_tick(&h,3000,accept,NULL);
    check(num==bend_count,"held [ must not auto-repeat");
    report(&h,0,0,3010);
    check(seen[num-1].kind==XSSH_KEY_SYNTH_BEND_UP && seen[num-1].byte==1,"[ bend release");
    report(&h,0,0x30,3020); /* ] = up two semitones */
    check(seen[num-1].kind==XSSH_KEY_SYNTH_BEND_DOWN && seen[num-1].byte==2,"] bend press");
    report(&h,0,0,3030);
    check(seen[num-1].kind==XSSH_KEY_SYNTH_BEND_UP && seen[num-1].byte==2,"] bend release");
    /* C is a preset trigger, not a note or an auto-repeating SSH byte. */
    report(&h,0,0x06,3032);
    check(seen[num-1].kind==XSSH_KEY_SYNTH_PRESET,"C cycles synth preset");
    int preset_count=num;
    xssh_hid_keys_tick(&h,5000,accept,NULL);
    check(num==preset_count,"held C must not auto-repeat presets");
    report(&h,0,0,5010);
    report(&h,0,0x06,5020);
    check(num==preset_count+1 && seen[num-1].kind==XSSH_KEY_SYNTH_PRESET,
          "C retriggers once on next physical press");
    /* Drum toggle and numpad controls must remain distinct from piano keys. */
    report(&h,0,0,1034);
    report(&h,0x01,0x2c,1035); /* Ctrl+Space => DRUM toggle */
    check(seen[num-1].kind==XSSH_KEY_DRUM_TOGGLE,"Ctrl+Space while synth enabled");
    report(&h,0,0,1036);
    report(&h,0,0x59,1037); /* keypad 1 */
    check(seen[num-1].kind==XSSH_KEY_DRUM_PAD && seen[num-1].byte==1,"numpad 1 while synth enabled");
    report(&h,0,0,1038);
    report(&h,0,0x57,1039); /* keypad + */
    check(seen[num-1].kind==XSSH_KEY_DRUM_UP,"drum volume up while synth enabled");
    report(&h,0,0,1040);
    report(&h,0,0x56,1041); /* keypad - */
    check(seen[num-1].kind==XSSH_KEY_DRUM_DOWN,"drum volume down while synth enabled");
    report(&h,0,0,1042);
    report(&h,0,0x62,1043); /* keypad 0, swallowed when drums enabled */
    check(seen[num-1].kind==XSSH_KEY_DRUM_PAD && seen[num-1].byte==0,"numpad 0 while synth enabled");
    report(&h,0,0,1044);
    xssh_hid_keys_set_synth_mode(&h,0);
    report(&h,0,0,1044);
    report(&h,0,0x04,1045);
    check(seen[num-1].kind==XSSH_KEY_TEXT && seen[num-1].byte=='a',"normal SSH A after synth disabled");
    report(&h,0,0,1046);
    report(&h,0,0x2f,1047);
    check(seen[num-1].kind==XSSH_KEY_TEXT && seen[num-1].byte=='[',"[ remains regular SSH text when synth disabled");
    report(&h,0,0,1048);
    report(&h,0,0x30,1049);
    check(seen[num-1].kind==XSSH_KEY_TEXT && seen[num-1].byte==']',"] remains regular SSH text when synth disabled");
    report(&h,0,0,1050);
    report(&h,0,0x06,1055);
    check(seen[num-1].kind==XSSH_KEY_TEXT && seen[num-1].byte=='c',
          "C remains ordinary SSH text when synth disabled");
    report(&h,0,0,1056);
    report(&h,0x03,0x16,1060);
    check(seen[num-1].kind==XSSH_KEY_SYNTH_TOGGLE,"toggle works when synth off");
    puts("PASS: HID synth toggle, keydown, keyup, no auto-repeat, normal SSH fallback");
    return 0;
}
