; Star Trail. All code and artwork created for FangHe FC.
.segment "INES"
.byte "NES",$1A,1,1,2,0,0,0,0,0,0,0,0,0
.segment "CODE"
px=$00
py=$01
score=$02
joy=$03
tick=$04
blink=$05
speed=$06
previous=$07
best=$6001
reset:
    sei
    cld
    ldx #$ff
    txs
    inx
    stx $2000
    stx $2001
    stx $4010
    lda #$40
    sta $4017
    bit $2002
warm1: bit $2002
    bpl warm1
    lda #0
    ldx #0
clear: sta $0000,x
    sta $0100,x
    sta $0300,x
    sta $0400,x
    inx
    bne clear
    lda #$ff
oam: sta $0200,x
    inx
    bne oam
warm2: bit $2002
    bpl warm2
    lda $6000
    cmp #$5a
    bne initbest
    lda best
    cmp #9
    bcc valid
initbest: lda #$5a
    sta $6000
    lda #0
    sta best
valid: lda #$3f
    sta $2006
    lda #0
    sta $2006
    ldx #0
palette: lda colors,x
    sta $2007
    inx
    cpx #32
    bne palette
    lda #$20
    sta $2006
    lda #0
    sta $2006
    ldx #0
copy1: lda field,x
    sta $2007
    inx
    bne copy1
copy2: lda field+$100,x
    sta $2007
    inx
    bne copy2
copy3: lda field+$200,x
    sta $2007
    inx
    bne copy3
copy4: lda field+$300,x
    sta $2007
    inx
    bne copy4
    lda #0
    sta $2005
    sta $2005
    lda #110
    sta px
    lda #112
    sta py
    lda #1
    sta $4015
    lda #$80
    sta $2000
    lda #$1e
    sta $2001
loop: jmp loop
nmi:
    pha
    txa
    pha
    tya
    pha
    inc tick
    lda #1
    sta $4016
    lda #0
    sta $4016
    ldx #8
read: lda $4016
    lsr a
    rol joy
    dex
    bne read
    lda score
    cmp #8
    bne play
    lda previous
    eor #$ff
    and joy
    and #$10
    beq waitend
    jmp reset
waitend: jmp draw
play:
    lda #1
    bit joy
    bpl slow
    lda #3
slow: sta speed
    lda joy
    and #8
    beq down
    lda py
    cmp #62
    bcc down
    sbc speed
    sta py
down: lda joy
    and #4
    beq left
    lda py
    cmp #174
    bcs left
    clc
    adc speed
    sta py
left: lda joy
    and #2
    beq right
    lda px
    cmp #18
    bcc right
    sbc speed
    sta px
right: lda joy
    and #1
    beq collision
    lda px
    cmp #224
    bcs collision
    clc
    adc speed
    sta px
collision:
    ldx score
    lda px
    clc
    adc #16
    sec
    sbc starx,x
    cmp #24
    bcs draw
    lda py
    clc
    adc #16
    sec
    sbc stary,x
    cmp #24
    bcs draw
    inc score
    lda score
    cmp best
    bcc sound
    sta best
sound: lda #$88
    sta $4000
    lda #$00
    sta $4001
    lda pitches,x
    sta $4002
    lda #$08
    sta $4003
draw:
    lda joy
    sta previous
    ldx #0
ship: txa
    asl
    asl
    tay
    lda py
    clc
    adc offy,x
    sta $0200,y
    txa
    clc
    adc #10
    sta $0201,y
    lda #0
    sta $0202,y
    lda px
    clc
    adc offx,x
    sta $0203,y
    inx
    cpx #4
    bne ship
    ldx score
    cpx #8
    bne star
    lda #$ff
    sta $0210
    lda #$21
    sta $2006
    lda #$c4
    sta $2006
    ldx #0
banner: lda wintext,x
    sta $2007
    inx
    cpx #24
    bne banner
    jmp hud
star: lda stary,x
    sta $0210
    lda starx,x
    sta $0213
    lda #1
    sta $0212
    lda tick
    lsr
    lsr
    lsr
    lsr
    and #1
    clc
    adc #8
    sta $0211
hud:
    lda #$20
    sta $2006
    lda #$5a
    sta $2006
    lda score
    ora #$30
    sta $2007
    lda #$20
    sta $2006
    lda #$9c
    sta $2006
    lda best
    ora #$30
    sta $2007
    lda #0
    sta $2003
    lda #2
    sta $4014
    lda #0
    sta $2005
    sta $2005
    pla
    tay
    pla
    tax
    pla
irq: rti
starx: .byte 168,55,202,91,151,42,214,116
stary: .byte 116,74,158,151,67,122,92,165
offx: .byte 0,8,0,8
offy: .byte 0,0,8,8
pitches: .byte 213,190,169,160,142,127,113,106
wintext: .byte "ORBIT CLEAR! PRESS START"
colors: .byte $0f,$11,$21,$30,$0f,$01,$28,$38,$0f,$01,$11,$21,$0f,$00,$10,$20
        .byte $0f,$16,$2a,$30,$0f,$17,$28,$38,$0f,$01,$11,$21,$0f,$00,$10,$20
field: .incbin "field.bin"
.segment "VECTORS"
.word nmi,reset,irq
.segment "TILES"
.incbin "tiles.chr"
