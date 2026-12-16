#include "page.h"

#define PICK_ROWS 24

static bool same(const char *a, const char *b) { return a && !strcasecmp(a, b); }
static bool still_here(page_t *p, dnode_t *n) { return !p->cancel && node_contains(p->doc->root, n); }

const char *page_link(dnode_t *n) {
    n = n ? node_parent_tag(n, TAG_a) : NULL;
    return n ? attr_get(n, "href") : NULL;
}

void page_focus(page_t *p, dnode_t *n) {
    document_t *d = p->doc;
    dnode_t *old = d->focus;
    if (old == n) return;
    d->focus = NULL;
    if (old) {
        bool edited = old->edited;
        old->edited = false;
        if (edited) script_fire(p, old, "change", "Event", NULL);
        script_fire(p, old, "blur", "FocusEvent", NULL);
        script_fire(p, old, "focusout", "FocusEvent", NULL);
    }
    d->dirty |= DIRTY_STYLE | DIRTY_LAYOUT;
    if (!n || !still_here(p, n)) return;
    d->focus = n;
    script_fire(p, n, "focus", "FocusEvent", NULL);
    script_fire(p, n, "focusin", "FocusEvent", NULL);
}

static void tell_input(page_t *p, dnode_t *n, bool finished) {
    n->edited = !finished;
    p->doc->dirty |= DIRTY_LAYOUT | (finished ? DIRTY_STYLE : 0);
    script_fire(p, n, "input", "InputEvent", NULL);
    if (finished) script_fire(p, n, "change", "Event", NULL);
}

static void clear_group(page_t *p, dnode_t *n) {
    const char *name = attr_get(n, "name");
    if (!name) return;
    for (dnode_t *k = p->doc->root; k; k = node_after(k, p->doc->root)) {
        const char *other = k->tag == TAG_input && k != n ? attr_get(k, "name") : NULL;
        if (other && !strcmp(other, name) && same(control_kind(k), "radio") && form_of(k) == form_of(n) && control_checked(k)) k->checked = !k->checked;
    }
}

static void tick(page_t *p, dnode_t *n) {
    bool radio = same(control_kind(n), "radio");
    if (radio && control_checked(n)) return;
    if (radio) clear_group(p, n);
    n->checked = !n->checked;
    tell_input(p, n, true);
}

static struct { page_t *page; dnode_t *node; int first, count; char text[PICK_ROWS + 2][64]; } pick;

void page_forget(const page_t *p, bool closing) {
    if (pick.page == p && (closing || !node_contains(p->doc->root, pick.node))) pick.page = NULL;
}

static void choose(page_t *p, dnode_t *n, int choice) {
    dnode_t *o = select_option(n, choice, NULL);
    if (!o || attr_get(o, "disabled") || choice == select_choice(n)) return;
    n->choice = choice;
    tell_input(p, n, true);
}

static void option_text(dnode_t *o, char *out, int size) {
    textbuf_t b = {0};
    node_text(o, &b);
    const char *s = b.s ? b.s : "";
    while (isspace(*s)) s++;
    strlcpy(out, *s ? s : " ", size);
    for (int e = strlen(out); e > 1 && isspace(out[e - 1]); e--) out[e - 1] = 0;
    kfree(b.s);
}

static void open_pick(page_t *p, dnode_t *n, int first);

static void picked(int i, void *ctx) {
    page_t *p = ctx;
    if (pick.page != p || !still_here(p, pick.node)) return;
    int rows = MIN(PICK_ROWS, pick.count - pick.first);
    if (pick.first) i--;
    if (i < 0) open_pick(p, pick.node, MAX(0, pick.first - PICK_ROWS));
    else if (i >= rows) open_pick(p, pick.node, pick.first + PICK_ROWS);
    else choose(p, pick.node, pick.first + i);
}

static void open_pick(page_t *p, dnode_t *n, int first) {
    const char *labels[PICK_ROWS + 2];
    int count, k = 0;
    select_option(n, 0, &count);
    if (!count) return;
    pick.page = p;
    pick.node = n;
    pick.first = first;
    pick.count = count;
    if (first) strlcpy(pick.text[k++], "(earlier choices)", sizeof pick.text[0]);
    for (int i = first; i < count && i < first + PICK_ROWS; i++) option_text(select_option(n, i, NULL), pick.text[k++], sizeof pick.text[0]);
    if (first + PICK_ROWS < count) strlcpy(pick.text[k++], "(more choices)", sizeof pick.text[0]);
    for (int i = 0; i < k; i++) labels[i] = pick.text[i];
    wm_popup(p->w, wm_mouse_x(), wm_mouse_y(), labels, k, picked, p);
}

static bool usable(const dnode_t *n) {
    for (; n; n = n->parent) if ((control_is(n) || n->tag == TAG_button || n->tag == TAG_fieldset) && attr_get(n, "disabled")) return false;
    return true;
}

static dnode_t *labelled(dnode_t *label) {
    const char *id = attr_get(label, "for");
    if (id) return doc_by_id(label->doc, id);
    for (dnode_t *n = label; n; n = node_after(n, label)) if (control_is(n) || n->tag == TAG_button) return n;
    return NULL;
}

static void submit(page_t *p, dnode_t *form, dnode_t *by) {
    if (form && script_fire(p, form, "submit", "SubmitEvent", NULL) && still_here(p, form)) form_submit(p, form, by);
}

static void press(page_t *p, dnode_t *n) {
    const char *kind = n->tag == TAG_button ? attr_get(n, "type") : control_kind(n);
    dnode_t *form = form_of(n);
    if (same(kind, "button") || !form) return;
    if (!same(kind, "reset")) submit(p, form, n);
    else if (script_fire(p, form, "reset", "Event", NULL)) form_reset(form);
}

static void press_label(page_t *p, dnode_t *label, dnode_t *from) {
    dnode_t *to = labelled(label);
    if (!to || node_contains(to, from) || !usable(to)) return;
    if (control_text(to)) page_focus(p, to);
    if (script_fire(p, to, "click", "MouseEvent", NULL) && still_here(p, to)) page_click(p, to);
}

static void fold(page_t *p, dnode_t *details) {
    if (attr_get(details, "open")) attr_remove(details, "open");
    else attr_set(details, "open", "");
    script_fire(p, details, "toggle", "Event", NULL);
}

void page_click(page_t *p, dnode_t *n) {
    for (dnode_t *k = n; k; k = k->parent) {
        if ((control_is(k) || k->tag == TAG_button) && !usable(k)) return;
        switch (k->tag) {
        case TAG_input: {
            const char *kind = control_kind(k);
            if (same(kind, "checkbox") || same(kind, "radio")) tick(p, k);
            else if (same(kind, "file")) p->calls->tell(p->w, "Sending files is not supported yet");
            else if (!control_text(k) && !same(kind, "range")) press(p, k);
            return;
        }
        case TAG_button: press(p, k); return;
        case TAG_select: open_pick(p, k, 0); return;
        case TAG_label: press_label(p, k, n); return;
        case TAG_a:
            if (!attr_get(k, "href")) break;
            page_go(p, attr_get(k, "href"), false, same(attr_get(k, "target"), "_blank"));
            return;
        case TAG_summary:
            if (k->parent && k->parent->tag == TAG_details) { fold(p, k->parent); return; }
            break;
        }
    }
}

static bool takes_focus(const dnode_t *n) {
    if (control_is(n) || n->tag == TAG_button) return usable(n);
    return (n->tag == TAG_a && attr_get(n, "href")) || attr_get(n, "tabindex");
}

static void pointer_styles(page_t *p) {
    if (css_hot(p->doc)) p->doc->dirty |= DIRTY_STYLE | DIRTY_LAYOUT;
}

void page_down(page_t *p, int x, int y, int button, int mods) {
    input_t in = {x, y, button, mods, NULL};
    page_layout(p);
    dnode_t *n = page_hit(p->doc, x, y, p->scroll), *to = n;
    p->doc->pressed = n;
    pointer_styles(p);
    if (!n) return;
    script_fire(p, n, "pointerdown", "PointerEvent", &in);
    if (!script_fire(p, n, "mousedown", "MouseEvent", &in) || button || !still_here(p, n)) return;
    while (to && !takes_focus(to)) to = to->parent;
    page_focus(p, to);
    if (!still_here(p, n)) return;
    page_layout(p);
    if (!control_is(n) || !usable(n)) return;
    control_click(n, x, y + p->scroll);
    p->doc->dirty |= DIRTY_LAYOUT;
    if (same(control_kind(n), "range")) tell_input(p, n, true);
}

void page_up(page_t *p, int x, int y, int button, int mods) {
    input_t in = {x, y, button, mods, NULL};
    page_layout(p);
    dnode_t *n = page_hit(p->doc, x, y, p->scroll), *was = p->doc->pressed;
    p->doc->pressed = NULL;
    pointer_styles(p);
    if (!n) return;
    script_fire(p, n, "pointerup", "PointerEvent", &in);
    script_fire(p, n, "mouseup", "MouseEvent", &in);
    if (!was || !still_here(p, n)) return;
    while (n && !node_contains(n, was)) n = n->parent;
    if (!n || n->type != NODE_ELEMENT) return;
    if (button) { script_fire(p, n, button == 2 ? "contextmenu" : "auxclick", "MouseEvent", &in); return; }
    if (script_fire(p, n, "click", "MouseEvent", &in) && still_here(p, n)) page_click(p, n);
}

void page_move(page_t *p, int x, int y) {
    document_t *d = p->doc;
    if (d->dirty) return;
    input_t in = {.x = x, .y = y};
    dnode_t *n = page_hit(d, x, y, p->scroll), *old = d->hover;
    if (n) script_fire(p, n, "mousemove", "MouseEvent", &in);
    if (n == old || (n && !still_here(p, n))) return;
    d->hover = n;
    pointer_styles(p);
    if (old) script_fire(p, old, "mouseout", "MouseEvent", &in);
    for (dnode_t *k = old; k && !node_contains(k, n); k = k->parent) script_fire(p, k, "mouseleave", "MouseEvent", &in);
    if (n) script_fire(p, n, "mouseover", "MouseEvent", &in);
    for (dnode_t *k = n; k && !node_contains(k, old); k = k->parent) script_fire(p, k, "mouseenter", "MouseEvent", &in);
}

static void next_focus(page_t *p, int step) {
    document_t *d = p->doc;
    dnode_t *first = NULL, *last = NULL, *before = NULL, *after = NULL;
    bool past = false;
    for (dnode_t *n = d->root; n; n = node_after(n, d->root)) {
        if (n == d->focus) { past = true; continue; }
        const char *order = attr_get(n, "tabindex");
        if (!takes_focus(n) || !n->style || n->w <= 0 || (order && *order == '-')) continue;
        if (!first) first = n;
        last = n;
        if (!past) before = n;
        else if (!after) after = n;
    }
    dnode_t *to = step > 0 ? after ? after : first : before ? before : last;
    page_focus(p, to);
    page_layout(p);
    if (to && still_here(p, to) && (to->y < p->scroll || to->y + to->h > p->scroll + d->view_h)) p->calls->scroll(p->w, to->y - 40);
}

static bool use_key(page_t *p, dnode_t *n, key_t k) {
    if (k.key == K_TAB) { next_focus(p, k.mods & MOD_SHIFT ? -1 : 1); return true; }
    if (!n || !still_here(p, n)) return false;
    if (control_is(n) && control_key(n, k)) {
        tell_input(p, n, !control_text(n));
        return true;
    }
    if (k.key == K_ENTER && control_text(n)) {
        dnode_t *form = form_of(n);
        if (n->edited) { n->edited = false; script_fire(p, n, "change", "Event", NULL); }
        if (form && still_here(p, form)) submit(p, form, NULL);
        return true;
    }
    if (k.key != K_ENTER && (k.key != ' ' || n->tag == TAG_a)) return false;
    if (script_fire(p, n, "click", "MouseEvent", NULL) && still_here(p, n)) page_click(p, n);
    return true;
}

bool page_key(page_t *p, key_t k) {
    document_t *d = p->doc;
    dnode_t *n = d->focus ? d->focus : doc_find_tag(d, TAG_body);
    input_t in = {.mods = k.mods, .key = &k};
    if (!n) return false;
    bool on = script_fire(p, n, "keydown", "KeyboardEvent", &in), letter = k.key >= ' ' && k.key < K_UP && !(k.mods & (MOD_CTRL | MOD_ALT));
    if (on && !p->cancel && (letter || k.key == K_ENTER)) on = script_fire(p, n, "keypress", "KeyboardEvent", &in);
    if (p->cancel) return true;
    bool used = !on || use_key(p, d->focus, k);
    if (!p->cancel && d->focus) script_fire(p, d->focus, "keyup", "KeyboardEvent", &in);
    return used;
}
