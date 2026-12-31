// Both measurement and drawing must shape the same runs. Keep the fast path for
// names the requested face already covers. Only consult Fontconfig after a miss.
#include <hb-ft.h>
#include <string.h>
#define EXTRA_FACES 24
typedef struct {
    FT_Face ft;
    hb_font_t *hb;
    FcPattern *source;
    unsigned size;
} ExtraFace;
typedef struct {
    FcFontSet *order;
    ExtraFace faces[EXTRA_FACES];
    hb_buffer_t *run;
    unsigned used;
} Letters;

static inline void letters_destroy(Letters *l) {
    for (unsigned i = 0; i < l->used; ++i) {
        hb_font_destroy(l->faces[i].hb);
        FT_Done_Face(l->faces[i].ft);
    }
    if (l->run) hb_buffer_destroy(l->run);
    if (l->order) FcFontSetDestroy(l->order);
}

// Slots are never reused. The atlas and the shape cache can outlive a change of size.
static inline unsigned letters_find(Letters *l, FT_Library ft, uint32_t cp, unsigned size) {
    if (!l->order) {
        FcPattern *p = FcPatternCreate();
        if (!p) return 0;
        FcPatternAddString(p, FC_FAMILY, (FcChar8 *)"sans-serif");
        FcPatternAddBool(p, FC_OUTLINE, FcTrue);
        FcConfigSubstitute(NULL, p, FcMatchPattern);
        FcDefaultSubstitute(p);
        FcResult status;
        l->order = FcFontSort(NULL, p, FcFalse, NULL, &status);
        FcPatternDestroy(p);
        if (!l->order) return 0;
    }
    for (int n = 0; n < l->order->nfont; ++n) {
        FcPattern *p = l->order->fonts[n];
        FcCharSet *chars;
        FcBool outline;
        if (FcPatternGetCharSet(p, FC_CHARSET, 0, &chars) != FcResultMatch ||
            !FcCharSetHasChar(chars, cp) ||
            FcPatternGetBool(p, FC_OUTLINE, 0, &outline) != FcResultMatch || !outline) continue;
        unsigned i = 0;
        while (i < l->used && l->faces[i].source != p) ++i;
        if (i == EXTRA_FACES) continue;
        ExtraFace *e = &l->faces[i];
        if (i == l->used) {
            char path[4096];
            int index;
            if (!ui_fc_copy_file(p, path, sizeof(path), &index, NULL) ||
                FT_New_Face(ft, path, index, &e->ft)) continue;
            e->source = p;
            e->hb = hb_ft_font_create_referenced(e->ft);
            ++l->used;
        }
        if (e->size != size) {
            if (FT_Set_Char_Size(e->ft, 0, size * 16u, 72, 72)) continue;
            hb_ft_font_changed(e->hb);
            e->size = size;
        }
        if (FT_Get_Char_Index(e->ft, cp)) return i + 1;
    }
    return 0;
}

static inline void letters_shape(Letters *l, FT_Library library, unsigned size,
        hb_font_t *font, FT_Face face, hb_buffer_t *buf, const uint8_t *s, uint32_t len) {
    ui_hb_shape_utf8(font, face, buf, s, len);
    unsigned count;
    hb_glyph_info_t *info = hb_buffer_get_glyph_infos(buf, &count);
    unsigned i = 0;
    while (i < count && info[i].codepoint) ++i;
    if (i == count) return;

    if (!l->run) l->run = hb_buffer_create();
    if (!hb_buffer_allocation_successful(l->run)) return;
    bool rtl = hb_buffer_get_direction(buf) == HB_DIRECTION_RTL;
    hb_buffer_clear_contents(buf);
    hb_buffer_set_content_type(buf, HB_BUFFER_CONTENT_TYPE_GLYPHS);
    unsigned start = 0, slot = 0;
    for (unsigned at = 0; ; ) {
        unsigned next = 0;
        if (at < len) {
            uint32_t cp = ui_utf8_scalar_at(s, len, at);
            if (cp == 0x200d || cp == 0xfe0f || cp == 0xfe0e) next = slot;
            else if (cp >= 32 && !FT_Get_Char_Index(face, cp))
                next = letters_find(l, library, cp, size);
        }
        if ((at == len || next != slot) && at > start) {
            ExtraFace *e = slot ? &l->faces[slot - 1] : NULL;
            ui_hb_shape_utf8(e ? e->hb : font, e ? e->ft : face, l->run, s + start, at - start);
            info = hb_buffer_get_glyph_infos(l->run, &count);
            hb_glyph_position_t *pos = hb_buffer_get_glyph_positions(l->run, NULL);
            bool spaces = true;
            for (i = 0; i < count; ++i) {
                info[i].cluster += start;
                if (s[info[i].cluster] != ' ') spaces = false;
                unsigned which = slot;
                // No family covered this scalar. Prefer an explicit replacement mark.
                if (!info[i].codepoint && s[info[i].cluster] >= 32) {
                    which = letters_find(l, library, 0xfffd, size);
                    if (which) {
                        ExtraFace *mark = &l->faces[which - 1];
                        info[i].codepoint = FT_Get_Char_Index(mark->ft, 0xfffd);
                        pos[i].x_advance = hb_font_get_glyph_h_advance(mark->hb, info[i].codepoint);
                    }
                }
                // The renderer reserves 24 bits for glyph IDs. Carry the face
                // in the high byte until the draw path splits them again.
                info[i].codepoint |= which << 24;
            }
            // The primary face can split Arabic words at spaces. Undo the final
            // reversal inside each shaped run, except spaces which inherit the line direction.
            if (rtl && count > 1 && !spaces) hb_buffer_reverse(l->run);
            hb_buffer_append(buf, l->run, 0, count);
            start = at;
        }
        if (at == len) break;
        slot = next;
        do { ++at; } while (at < len && (s[at] & 0xc0) == 0x80);
    }
    if (rtl) hb_buffer_reverse(buf);
}
