/* USB HID Boot Keyboard -> US ANSI terminal key/character translation.
   Portable logic kept separate from the nxdk OHCI driver for native tests. */
#include "hid_keys.h"
#include <string.h>

#define MOD_CTRL  0x11u /* left/right Ctrl */
#define MOD_SHIFT 0x22u /* left/right Shift */
#define MOD_ALT   0x44u /* left/right Alt */
#define REPEAT_DELAY 440u
#define REPEAT_INTERVAL 45u

static int in_report(const uint8_t r[8], uint8_t key) {
    for(int i=2;i<8;i++) if(r[i]==key)return 1;
    return 0;
}

static void emit_byte(XsshKeySink sink,void *ctx,unsigned char byte) {
    XsshKeyEvent e={XSSH_KEY_TEXT,byte,NULL};sink(ctx,e);
}
static void emit_seq(XsshKeySink sink,void *ctx,const char *seq) {
    XsshKeyEvent e={XSSH_KEY_SEQUENCE,0,seq};sink(ctx,e);
}
static void emit_special(XsshKeySink sink,void *ctx,XsshKeyKind kind) {
    XsshKeyEvent e={kind,0,NULL};sink(ctx,e);
}

/* Standard US boot keyboard: printable keys, no locale/IME translation. */
static unsigned char printable(uint8_t key,int shift,int caps) {
    static const char digits[]="1234567890";
    static const char shifted_digits[]="!@#$%^&*()";
    static const char punct[]="-=[]\\#;'`,./";
    static const char punct_shift[]="_+{}|~:\"~<>?";
    if(key>=0x04 && key<=0x1d) {
        unsigned char ch=(unsigned char)('a'+key-0x04);
        return (shift ^ caps)?(unsigned char)(ch-'a'+'A'):ch;
    }
    if(key>=0x1e && key<=0x27)
        return (unsigned char)(shift?shifted_digits[key-0x1e]:digits[key-0x1e]);
    if(key==0x2c)return ' ';
    if(key>=0x2d && key<=0x38)
        return (unsigned char)(shift?punct_shift[key-0x2d]:punct[key-0x2d]);
    if(key==0x64)return shift?'|':'\\'; /* non-US ISO key, US approximation */
    if(key>=0x54 && key<=0x57) {
        static const char ops[]="/*-+";
        return (unsigned char)ops[key-0x54];
    }
    if(key>=0x59 && key<=0x61) { /* numeric keypad 1..9 */
        static const char pad[]="123456789";
        return (unsigned char)pad[key-0x59];
    }
    if(key==0x62)return '0';
    if(key==0x63)return '.';
    if(key==0x67)return '=';
    return 0;
}

static const char *sequence_for(uint8_t key,int shift) {
    switch(key) {
        case 0x2b: return shift?"\033[Z":NULL; /* Shift-Tab */
        case 0x3a: return "\033OP"; /* F1 */
        case 0x3b: return "\033OQ";
        case 0x3c: return "\033OR";
        case 0x3d: return "\033OS";
        case 0x3e: return "\033[15~";
        case 0x3f: return "\033[17~";
        case 0x40: return "\033[18~";
        case 0x41: return "\033[19~";
        case 0x42: return "\033[20~";
        case 0x43: return "\033[21~";
        case 0x44: return "\033[23~";
        case 0x45: return "\033[24~";
        case 0x49: return "\033[2~"; /* Insert */
        case 0x4a: return "\033[H";  /* Home */
        case 0x4b: return "\033[5~"; /* Page Up */
        case 0x4c: return "\033[3~"; /* Delete */
        case 0x4d: return "\033[F";  /* End */
        case 0x4e: return "\033[6~"; /* Page Down */
        case 0x4f: return "\033[C";  /* Right */
        case 0x50: return "\033[D";  /* Left */
        case 0x51: return "\033[B";  /* Down */
        case 0x52: return "\033[A";  /* Up */
        default: return NULL;
    }
}

/* Piano mapping: white A S D F G H J K L ; and black W E T Y U O P.
   Semitone offsets start at C4 (octave is adjustable in synth mode). */
static int synth_note(uint8_t key){
    switch(key){
    case 0x04:return 0;  /* A */
    case 0x1a:return 1;  /* W */
    case 0x16:return 2;  /* S */
    case 0x08:return 3;  /* E */
    case 0x07:return 4;  /* D */
    case 0x09:return 5;  /* F */
    case 0x17:return 6;  /* T */
    case 0x0a:return 7;  /* G */
    case 0x1c:return 8;  /* Y */
    case 0x0b:return 9;  /* H */
    case 0x18:return 10; /* U */
    case 0x0d:return 11; /* J */
    case 0x0e:return 12; /* K */
    case 0x12:return 13; /* O */
    case 0x0f:return 14; /* L */
    case 0x13:return 15; /* P */
    case 0x33:return 16; /* ; */
    default:return -1;
    }
}
static void emit_note(XsshKeySink sink,void *ctx,int note,int down){
    XsshKeyEvent event={down?XSSH_KEY_SYNTH_DOWN:XSSH_KEY_SYNTH_UP,(unsigned char)note,NULL};
    sink(ctx,event);
}
static int synth_bend_key(uint8_t key){
    if(key==0x2f)return 1; /* [ */
    if(key==0x30)return 2; /* ] */
    return 0;
}
static void emit_bend(XsshKeySink sink,void *ctx,int bend,int down){
    XsshKeyEvent event={down?XSSH_KEY_SYNTH_BEND_DOWN:XSSH_KEY_SYNTH_BEND_UP,
                        (unsigned char)bend,NULL};
    sink(ctx,event);
}

static void send_key(XsshHidKeys *s,uint8_t key,uint8_t mods,
                     XsshKeySink sink,void *ctx) {
    int shift=(mods & MOD_SHIFT)!=0;
    int ctrl=(mods & MOD_CTRL)!=0;
    int alt=(mods & MOD_ALT)!=0;
    unsigned char ch;
    const char *seq;

    if(ctrl && shift && key==0x16){
        emit_special(sink,ctx,XSSH_KEY_SYNTH_TOGGLE);return;
    }
    if(s->synth_mode && !ctrl && !alt){
        if(key==0x06){emit_special(sink,ctx,XSSH_KEY_SYNTH_PRESET);return;} /* C */
        int bend=synth_bend_key(key);
        if(bend){emit_bend(sink,ctx,bend,1);return;}
        int note=synth_note(key);
        if(note>=0){emit_note(sink,ctx,note,1);return;}
    }
    /* Ctrl+= (Shift not required; Ctrl+Shift+= also works) / Ctrl+minus. These are local
       XSSH shortcuts and must never reach the remote shell. */
    if(ctrl && (key==0x2e || key==0x57)) {
        emit_special(sink,ctx,XSSH_KEY_FONT_INCREASE);return;
    }
    if(ctrl && (key==0x2d || key==0x56)) {
        emit_special(sink,ctx,XSSH_KEY_FONT_DECREASE);return;
    }
    if(ctrl && shift && key==0x05){emit_special(sink,ctx,XSSH_KEY_WALLPAPER_NEXT);return;}
    if(ctrl && shift && key==0x10){emit_special(sink,ctx,XSSH_KEY_WALLPAPER_MARGIN);return;}
    if(ctrl && shift && key==0x12){emit_special(sink,ctx,XSSH_KEY_WALLPAPER_OPACITY);return;}
    if(ctrl && key==0x2c){emit_special(sink,ctx,XSSH_KEY_DRUM_TOGGLE);return;}
    if(key>=0x59 && key<=0x62){
        XsshKeyEvent e={XSSH_KEY_DRUM_PAD,(unsigned char)(key==0x62?0:key-0x58),NULL};
        sink(ctx,e);return;
    }
    if(key==0x57){emit_special(sink,ctx,XSSH_KEY_DRUM_UP);return;}
    if(key==0x56){emit_special(sink,ctx,XSSH_KEY_DRUM_DOWN);return;}
    if(ctrl && key==0x17) { /* Ctrl+T */
        emit_special(sink,ctx,XSSH_KEY_THEME_TOGGLE);return;
    }
    if(ctrl && key==0x13) { /* Ctrl+P */
        emit_special(sink,ctx,XSSH_KEY_MUSIC_TOGGLE);return;
    }
    if(ctrl && (key==0x50 || key==0x4f)) { /* Ctrl+Left/Right */
        emit_special(sink,ctx,shift ?
            (key==0x50 ? XSSH_KEY_MUSIC_SEEK_BACK : XSSH_KEY_MUSIC_SEEK_FORWARD) :
            (key==0x50 ? XSSH_KEY_MUSIC_PREVIOUS : XSSH_KEY_MUSIC_NEXT));return;
    }
    if(ctrl && key==0x52) { /* Ctrl+Up */
        emit_special(sink,ctx,XSSH_KEY_MUSIC_VOLUME_UP);return;
    }
    if(ctrl && key==0x51) { /* Ctrl+Down */
        emit_special(sink,ctx,XSSH_KEY_MUSIC_VOLUME_DOWN);return;
    }
    if(ctrl && key==0x09) { /* HID F = Ctrl+F: cycle local font. */
        emit_special(sink,ctx,XSSH_KEY_FONT_CYCLE);return;
    }
    if(key==0x39) {s->caps_lock^=1;return;}
    if(key==0x53) return; /* NumLock: keypad is always numeric in this port */
    if(key==0x28 || key==0x58) {emit_special(sink,ctx,XSSH_KEY_ENTER);return;}
    if(key==0x2a) {emit_special(sink,ctx,XSSH_KEY_BACKSPACE);return;}
    if(key==0x29) {emit_byte(sink,ctx,27);return;}
    seq=sequence_for(key,shift);
    if(seq) {emit_seq(sink,ctx,seq);return;}
    if(key==0x2b) {emit_byte(sink,ctx,9);return;}
    ch=printable(key,shift,s->caps_lock);
    if(!ch) return;
    if(ctrl) {
        /* All letter keys map to ASCII control codes, irrespective of CapsLock. */
        if(key>=0x04 && key<=0x1d)ch=(unsigned char)(1+key-0x04);
        else if(ch==' ' || ch=='@')ch=0;
        else if(ch=='[' || ch=='{')ch=27;
        else if(ch=='\\' || ch=='|')ch=28;
        else if(ch==']' || ch=='}')ch=29;
        else if(ch=='^')ch=30;
        else if(ch=='_')ch=31;
        else if(ch=='?')ch=127;
        else return;
    }
    if(alt)emit_byte(sink,ctx,27); /* Alt as Meta prefix */
    emit_byte(sink,ctx,ch);
}

void xssh_hid_keys_reset(XsshHidKeys *s) {memset(s,0,sizeof(*s));}
void xssh_hid_keys_set_synth_mode(XsshHidKeys *s,int enabled){
    s->synth_mode=enabled?1:0;
}

void xssh_hid_keys_report(XsshHidKeys *s,const uint8_t report[8],
                          uint32_t now_ms,XsshKeySink sink,void *ctx) {
    uint8_t next_repeat=0;
    /* HID rollover/error usages 0x01..0x03 must not be treated as releases. */
    for(int i=2;i<8;i++)if(report[i]>=1 && report[i]<=3)return;
    /* Physical key releases are essential for sustained synth notes.
       Only perform this translation in synth mode; ordinary SSH input is
       unaffected when the overlay is closed. */
    if(s->synth_mode){
        for(int i=2;i<8;i++){
            uint8_t key=s->previous[i];
            if(key && !in_report(report,key)){
                int note=synth_note(key);
                if(note>=0)emit_note(sink,ctx,note,0);
                int bend=synth_bend_key(key);
                if(bend)emit_bend(sink,ctx,bend,0);
            }
        }
    }
    for(int i=2;i<8;i++) {
        uint8_t key=report[i];
        if(!key || in_report(s->previous,key))continue;
        send_key(s,key,report[0],sink,ctx);
        if(key!=0x39 && key!=0x53 && !(key>=0x59 && key<=0x62) &&
           !(s->synth_mode && (synth_note(key)>=0 || synth_bend_key(key) || key==0x06)) &&
           !((report[0]&MOD_CTRL) && (report[0]&MOD_SHIFT) && key==0x16) &&
           !(report[0]&MOD_CTRL && (key==0x50 || key==0x4f)))next_repeat=key;
    }
    if(next_repeat) {
        s->repeat_key=next_repeat;
        s->repeat_at=now_ms+REPEAT_DELAY;
    } else if(s->repeat_key && !in_report(report,s->repeat_key)) {
        s->repeat_key=0;
    }
    memcpy(s->previous,report,8);
}

void xssh_hid_keys_tick(XsshHidKeys *s,uint32_t now_ms,
                        XsshKeySink sink,void *ctx) {
    if(!s->repeat_key || !in_report(s->previous,s->repeat_key))return;
    if((int32_t)(now_ms-s->repeat_at)>=0) {
        send_key(s,s->repeat_key,s->previous[0],sink,ctx);
        s->repeat_at=now_ms+((s->previous[0]&(MOD_CTRL|MOD_SHIFT))==(MOD_CTRL|MOD_SHIFT) && s->repeat_key==0x12?130u:REPEAT_INTERVAL);
    }
}
