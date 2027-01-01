/* tb_pairing_ui.m — see tb_pairing_ui.h. */

#import "tb_pairing_ui.h"

#import <AppKit/AppKit.h>

#include "tb_i18n.h"

static NSPanel *g_panel;
static NSString *g_shown;
static int g_cancelled;

static NSString *tb_pairing_ui_text(const char *key, const char *mac_name) {
    char text[512];
    const struct tb_i18n_pair pairs[] = { { "mac", mac_name ? mac_name : "" } };
    tb_i18n_format(text, sizeof(text), key, pairs, 1);
    /* The name comes from another Mac and may not be valid UTF-8. */
    return [NSString stringWithUTF8String:text] ?: [NSString stringWithUTF8String:tb_i18n_get(key)] ?: @"";
}

@interface TBPairingCancel : NSObject
@end

@implementation TBPairingCancel
- (void)cancel:(id)sender {
    (void)sender;
    g_cancelled = 1;
}
@end

static TBPairingCancel *g_cancel_target;

void tb_pairing_ui_hide(void) {
    if (!g_panel) return;
    [g_panel orderOut:nil];
    g_panel = nil;
    g_shown = nil;
}

void tb_pairing_ui_show(const char *mac_name, const char *code) {
    NSString *digits = [NSString stringWithUTF8String:code ? code : ""];
    if (digits.length != 6) return;
    if (g_panel && [g_shown isEqualToString:digits]) return;
    tb_pairing_ui_hide();

    const CGFloat width = 440.0, margin = 24.0;
    NSTextField *title = [NSTextField labelWithString:tb_pairing_ui_text("receiver.pairing.title", mac_name)];
    title.font = [NSFont boldSystemFontOfSize:15.0];
    NSTextField *number = [NSTextField labelWithString:
        [NSString stringWithFormat:@"%@ %@", [digits substringToIndex:3], [digits substringFromIndex:3]]];
    number.font = [NSFont monospacedDigitSystemFontOfSize:52.0 weight:NSFontWeightMedium];
    NSTextField *text = [NSTextField wrappingLabelWithString:tb_pairing_ui_text("receiver.pairing.text", mac_name)];
    text.textColor = NSColor.secondaryLabelColor;
    for (NSTextField *field in @[ title, number, text ]) {
        field.alignment = NSTextAlignmentCenter;
        field.selectable = NO;
    }
    title.lineBreakMode = NSLineBreakByTruncatingMiddle;

    if (!g_cancel_target) g_cancel_target = [[TBPairingCancel alloc] init];
    NSButton *cancel = [NSButton buttonWithTitle:tb_pairing_ui_text("receiver.pairing.cancel", "")
                                          target:g_cancel_target
                                          action:@selector(cancel:)];

    const CGFloat inner = width - 2 * margin;
    const CGFloat text_height = ceil([text sizeThatFits:NSMakeSize(inner, CGFLOAT_MAX)].height);
    [cancel sizeToFit];
    CGFloat y = 18.0;
    cancel.frame = NSMakeRect((width - NSWidth(cancel.frame)) / 2, y, NSWidth(cancel.frame), NSHeight(cancel.frame));
    y = NSMaxY(cancel.frame) + 14.0;
    text.frame = NSMakeRect(margin, y, inner, text_height);
    y = NSMaxY(text.frame) + 10.0;
    number.frame = NSMakeRect(margin, y, inner, 64.0);
    y = NSMaxY(number.frame) + 8.0;
    title.frame = NSMakeRect(margin, y, inner, 20.0);
    y = NSMaxY(title.frame) + 16.0;

    NSPanel *panel = [[NSPanel alloc] initWithContentRect:NSMakeRect(0, 0, width, y)
                                                styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskNonactivatingPanel
                                                  backing:NSBackingStoreBuffered
                                                    defer:NO];
    panel.title = @"TargetBridge Receiver";
    panel.releasedWhenClosed = NO;
    panel.hidesOnDeactivate = NO;
    panel.level = NSStatusWindowLevel;
    panel.collectionBehavior = NSWindowCollectionBehaviorCanJoinAllSpaces |
                               NSWindowCollectionBehaviorFullScreenAuxiliary;
    for (NSView *view in @[ title, number, text, cancel ]) [panel.contentView addSubview:view];
    [panel center];
    [panel orderFrontRegardless];
    g_panel = panel;
    g_shown = digits;
}

int tb_pairing_ui_take_cancel(void) {
    const int cancelled = g_cancelled;
    g_cancelled = 0;
    return cancelled;
}

int tb_pairing_ui_confirm_removal(const char *mac_name) {
    NSAlert *alert = [[NSAlert alloc] init];
    alert.messageText = tb_pairing_ui_text("receiver.pairing.remove_title", mac_name);
    alert.informativeText = tb_pairing_ui_text("receiver.pairing.remove_text", mac_name);
    [alert addButtonWithTitle:tb_pairing_ui_text("receiver.pairing.remove", mac_name)];
    [alert addButtonWithTitle:tb_pairing_ui_text("receiver.pairing.cancel", "")];
    [NSApp activateIgnoringOtherApps:YES];
    return [alert runModal] == NSAlertFirstButtonReturn;
}
