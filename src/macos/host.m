#import <Cocoa/Cocoa.h>
#import <Carbon/Carbon.h>
#import <ApplicationServices/ApplicationServices.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "engine.h"

static NSString *Convert(NSString *source, BOOL phrases) {
    NSUInteger n = source.length;
    if (n >= SIZE_MAX / sizeof(uint16_t) - 1) return nil;
    uint16_t *input = calloc(n + 1, sizeof(*input));
    if (!input) return nil;
    [source getCharacters:input range:NSMakeRange(0, n)];
    for (NSUInteger i=0; i<n; i++) if (!input[i]) { free(input); return nil; }
    NSString *path = [NSBundle.mainBundle pathForResource:@"HanJian" ofType:@"dat"];
    uint16_t *output = path ? hj_convert(input, phrases, path.fileSystemRepresentation) : NULL;
    free(input);
    if (!output) return nil;
    size_t len=0;
    while (output[len]) len++;
    NSString *result = [[NSString alloc] initWithCharacters:output length:len];
    free(output);
    return result;
}

static id Attribute(AXUIElementRef element, CFStringRef name) {
    CFTypeRef value=NULL;
    if (!element || AXUIElementCopyAttributeValue(element,name,&value)!=kAXErrorSuccess) return nil;
    return CFBridgingRelease(value);
}

static BOOL RangeOf(id element, CFRange *range) {
    id value=Attribute((__bridge AXUIElementRef)element,kAXSelectedTextRangeAttribute);
    return value && CFGetTypeID((__bridge CFTypeRef)value)==AXValueGetTypeID()
        && AXValueGetValue((__bridge AXValueRef)value,kAXValueCFRangeType,range)
        && range->location >= 0 && range->length >= 0;
}

static NSString *TextForRange(id element, CFRange range) {
    if (range.location<0 || range.length<0) return nil;
    AXValueRef param=AXValueCreate(kAXValueCFRangeType,&range);
    CFTypeRef value=NULL;
    if (!param) return nil;
    AXUIElementCopyParameterizedAttributeValue((__bridge AXUIElementRef)element,
        kAXStringForRangeParameterizedAttribute,param,&value);
    CFRelease(param);
    id result=CFBridgingRelease(value);
    return [result isKindOfClass:NSString.class] ? result : nil;
}

@interface HJSelection : NSObject
@property pid_t pid;
@property(strong) id element;
@property(copy) NSString *text;
@property CFRange range;
@property BOOL hasRange;
@end
@implementation HJSelection
@end

static HJSelection *Selection(BOOL readText) {
    NSRunningApplication *app=NSWorkspace.sharedWorkspace.frontmostApplication;
    if (!app || app.processIdentifier==NSProcessInfo.processInfo.processIdentifier) return nil;
    AXUIElementRef root=AXUIElementCreateApplication(app.processIdentifier);
    if (!root) return nil;
    AXUIElementSetMessagingTimeout(root,0.4f);
    id element=Attribute(root,kAXFocusedUIElementAttribute);
    CFRelease(root);
    if (!element || CFGetTypeID((__bridge CFTypeRef)element)!=AXUIElementGetTypeID()) return nil;
    AXUIElementRef ax=(__bridge AXUIElementRef)element;
    AXUIElementSetMessagingTimeout(ax,0.4f);
    if ([Attribute(ax,kAXSubroleAttribute) isEqual:(__bridge NSString *)kAXSecureTextFieldSubrole]) return nil;
    HJSelection *selection=[HJSelection new];
    selection.pid=app.processIdentifier; selection.element=element;
    CFRange range;
    selection.hasRange=RangeOf(element,&range);
    if (selection.hasRange) selection.range=range;
    if (!readText || (selection.hasRange && range.length==0)) return selection;
    id value=Attribute(ax,kAXSelectedTextAttribute);
    if ([value isKindOfClass:NSString.class]) selection.text=value;
    else if (selection.hasRange && range.length>0) selection.text=TextForRange(element,range);
    return selection;
}

static BOOL SameElement(HJSelection *a,HJSelection *b) {
    return a && b && a.pid==b.pid && CFEqual((__bridge CFTypeRef)a.element,(__bridge CFTypeRef)b.element);
}
static BOOL SameSelection(HJSelection *a,HJSelection *b) {
    return SameElement(a,b) && [a.text isEqual:b.text] && a.hasRange==b.hasRange &&
           (!a.hasRange || (a.range.location==b.range.location && a.range.length==b.range.length));
}

/* File URLs, promised files, opaque/private metadata and lazy object types are
   deliberately left with their original owner. Keep the item boundaries. */
static NSArray<NSPasteboardItem *> *Snapshot(NSPasteboard *pb,NSInteger version) {
    NSSet *allowed=[NSSet setWithArray:@[@"public.utf8-plain-text",@"public.utf16-plain-text",
        @"public.utf16-external-plain-text",@"public.rtf",@"public.html",
        @"public.png",@"public.jpeg",@"public.tiff",@"NSStringPboardType"]];
    NSArray *items=pb.pasteboardItems;
    if (!items && pb.types.count) return nil;
    NSMutableArray *saved=[NSMutableArray array];
    for (NSPasteboardItem *item in items)
        for (NSString *type in item.types) if (![allowed containsObject:type]) return nil;
    for (NSPasteboardItem *item in items) {
        NSPasteboardItem *copy=[NSPasteboardItem new];
        if (!item.types.count) return nil;
        for (NSString *type in item.types) {
            NSData *data=[item dataForType:type];
            if (!data || ![copy setData:data forType:type]) return nil;
        }
        [saved addObject:copy];
    }
    return pb.changeCount==version ? saved : nil;
}

static BOOL Chord(pid_t pid, CGKeyCode key) {
    CGEventSourceRef source=CGEventSourceCreate(kCGEventSourceStatePrivate);
    CGEventRef down=CGEventCreateKeyboardEvent(source,key,true);
    CGEventRef up=CGEventCreateKeyboardEvent(source,key,false);
    BOOL ok=down && up;
    if (ok) {
        CGEventSetFlags(down,kCGEventFlagMaskCommand); CGEventSetFlags(up,kCGEventFlagMaskCommand);
        CGEventPostToPid(pid,down); CGEventPostToPid(pid,up);
    }
    if (down) CFRelease(down);
    if (up) CFRelease(up);
    if (source) CFRelease(source);
    return ok;
}

static const UInt32 codes[]={kVK_ANSI_A,kVK_ANSI_B,kVK_ANSI_C,kVK_ANSI_D,kVK_ANSI_E,kVK_ANSI_F,
    kVK_ANSI_G,kVK_ANSI_H,kVK_ANSI_I,kVK_ANSI_J,kVK_ANSI_K,kVK_ANSI_L,kVK_ANSI_M,kVK_ANSI_N,
    kVK_ANSI_O,kVK_ANSI_P,kVK_ANSI_Q,kVK_ANSI_R,kVK_ANSI_S,kVK_ANSI_T,kVK_ANSI_U,kVK_ANSI_V,
    kVK_ANSI_W,kVK_ANSI_X,kVK_ANSI_Y,kVK_ANSI_Z,kVK_F1,kVK_F2,kVK_F3,kVK_F4,kVK_F5,kVK_F6,
    kVK_F7,kVK_F8,kVK_F9,kVK_F10,kVK_F11,kVK_F12,kVK_ANSI_0,kVK_ANSI_1,kVK_ANSI_2,
    kVK_ANSI_3,kVK_ANSI_4,kVK_ANSI_5,kVK_ANSI_6,kVK_ANSI_7,kVK_ANSI_8,kVK_ANSI_9};
// These arrays are indexed by existing user defaults. Append new entries.
static const UInt32 mods[]={controlKey,optionKey,controlKey|optionKey,controlKey|shiftKey,
    optionKey|shiftKey,controlKey|optionKey|shiftKey,cmdKey|shiftKey,cmdKey|optionKey,0,
    cmdKey,cmdKey|controlKey,cmdKey|controlKey|optionKey,cmdKey|controlKey|shiftKey,
    cmdKey|optionKey|shiftKey,cmdKey|controlKey|optionKey|shiftKey,shiftKey};
enum { KeyCount=sizeof(codes)/sizeof(codes[0]), ModCount=sizeof(mods)/sizeof(mods[0]) };
static NSArray *ModNames(void) { return @[@"Control",@"Option",@"Control + Option",@"Control + Shift",
    @"Option + Shift",@"Control + Option + Shift",@"Command + Shift",@"Command + Option",@"单键",
    @"Command",@"Control + Command",@"⌃ + ⌥ + ⌘",@"⌃ + ⇧ + ⌘",@"⌥ + ⇧ + ⌘",@"⌃ + ⌥ + ⇧ + ⌘",@"Shift"]; }
// Carbon registers physical key codes. Show the letter printed by the user's
// current layout, and also protect the Command shortcuts on non-US layouts.
static NSString *LayoutCharacter(UInt32 code,UInt32 modifiers) {
    TISInputSourceRef source=TISCopyCurrentKeyboardLayoutInputSource();
    if (!source) return nil;
    CFDataRef data=TISGetInputSourceProperty(source,kTISPropertyUnicodeKeyLayoutData);
    NSString *result=nil;
    if (data && CFDataGetLength(data)>0) {
        const UCKeyboardLayout *layout=(const UCKeyboardLayout *)CFDataGetBytePtr(data);
        UInt32 dead=0; UniChar chars[8]; UniCharCount length=0;
        if (UCKeyTranslate(layout,(UInt16)code,kUCKeyActionDown,(modifiers>>8)&0xff,
                           LMGetKbdType(),kUCKeyTranslateNoDeadKeysMask,&dead,8,&length,chars)==noErr &&
            length>0 && length<=8) result=[NSString stringWithCharacters:chars length:length];
    }
    CFRelease(source);
    return result;
}
static NSString *KeyName(NSInteger ix) {
    if (ix<26 || ix>=38) {
        NSString *name=LayoutCharacter(codes[ix],0);
        if (name.length==1 && [name characterAtIndex:0]>=0x20) return name.uppercaseString;
    }
    if (ix<26) return [NSString stringWithFormat:@"%c",(int)('A'+ix)];
    if (ix<38) return [NSString stringWithFormat:@"F%ld",(long)(ix-25)];
    return [NSString stringWithFormat:@"%ld",(long)(ix-38)];
}
static BOOL ReservedCommandKey(UInt32 code) {
    if (code==kVK_ANSI_C || code==kVK_ANSI_V || code==kVK_ANSI_X || code==kVK_ANSI_Q) return YES;
    NSString *key=LayoutCharacter(code,cmdKey).lowercaseString;
    return key.length==1 && [@"cvxq" containsString:key];
}
static BOOL ShortcutAllowed(NSInteger key,NSInteger mod) {
    if (key<0 || key>=KeyCount || mod<0 || mod>=ModCount) return NO;
    BOOL functionKey=key>=26 && key<38;
    if (!functionKey && (mods[mod]==0 || mods[mod]==shiftKey)) return NO;
    return !(mods[mod]==cmdKey && ReservedCommandKey(codes[key]));
}
static NSInteger FindShortcutIndex(const UInt32 *values,NSInteger count,UInt32 value) {
    for (NSInteger i=0;i<count;i++) if (values[i]==value) return i;
    return -1;
}
static UInt32 CarbonModifiers(NSEventModifierFlags flags) {
    UInt32 result=0;
    if (flags & NSEventModifierFlagControl) result|=controlKey;
    if (flags & NSEventModifierFlagOption) result|=optionKey;
    if (flags & NSEventModifierFlagShift) result|=shiftKey;
    if (flags & NSEventModifierFlagCommand) result|=cmdKey;
    return result;
}
static BOOL ShortcutSelfTest(void) {
    if (ModNames().count!=ModCount || codes[16]!=kVK_ANSI_Q || mods[0]!=controlKey ||
        codes[33]!=kVK_F8 || mods[8]!=0) return NO;
    for (NSInteger key=0;key<KeyCount;key++)
        if (FindShortcutIndex(codes,KeyCount,codes[key])!=key) return NO;
    for (NSInteger mod=0;mod<ModCount;mod++)
        if (FindShortcutIndex(mods,ModCount,mods[mod])!=mod) return NO;
    NSInteger cmd=FindShortcutIndex(mods,ModCount,cmdKey);
    return cmd>=0 && !ShortcutAllowed(2,cmd) && !ShortcutAllowed(21,cmd) &&
        !ShortcutAllowed(23,cmd) && !ShortcutAllowed(16,cmd) && ShortcutAllowed(16,0) &&
        !ShortcutAllowed(16,8) && !ShortcutAllowed(38,8) && ShortcutAllowed(37,8) &&
        ShortcutAllowed(38,0) && !ShortcutAllowed(-1,0) && !ShortcutAllowed(16,ModCount) &&
        CarbonModifiers(NSEventModifierFlagOption|NSEventModifierFlagShift)==(optionKey|shiftKey);
}
static BOOL SystemShortcut(UInt32 code,UInt32 flags) {
    CFArrayRef list=NULL;
    if (CopySymbolicHotKeys(&list)!=noErr || !list) return NO;
    NSArray *systemKeys=CFBridgingRelease(list);
    for (NSDictionary *shortcut in systemKeys) {
        NSNumber *key=shortcut[(__bridge NSString *)kHISymbolicHotKeyCode];
        NSNumber *mod=shortcut[(__bridge NSString *)kHISymbolicHotKeyModifiers];
        if ([shortcut[(__bridge NSString *)kHISymbolicHotKeyEnabled] boolValue] &&
            key && mod && key.unsignedIntValue==code && mod.unsignedIntValue==flags) return YES;
    }
    return NO;
}

static const OSType signature=0x484a4d43; /* HJMC */
typedef NS_ENUM(NSInteger,HJPhase){ HJIdle,HJRelease,HJPaste };
@interface HJHost : NSObject <NSApplicationDelegate, NSWindowDelegate,NSTextViewDelegate> {
    EventHotKeyRef _binding;
    EventHandlerRef _handler;
    UInt32 _bindingID;
    NSInteger _key, _mod;
    BOOL _paused, _phrases, _only, _copyThis, _draftDirty;
    NSStatusItem *_status;
    NSMenuItem *_statusLine,*_pause,*_recover;
    NSWindow *_window;
    NSTextField *_message,*_keyInfo;
    NSPopUpButton *_keyMenu,*_modMenu;
    NSButton *_phraseBox,*_onlyBox,*_manualButton,*_copyButton;
    NSButton *_recordButton;
    id _recordMonitor;
    NSTextView *_editor;
    NSTimer *_timer;
    HJPhase _phase;
    HJSelection *_target,*_queued;
    NSInteger _queuedVersion;
    NSString *_converted;
    NSArray *_backup;
    NSInteger _ownedVersion,_initialVersion,_lastWrite;
    NSTimeInterval _deadline;
}
- (void)hotkey:(UInt32)identifier;
@end

static OSStatus HandleKey(EventHandlerCallRef next,EventRef event,void *context) {
    (void)next;
    EventHotKeyID hot={0};
    if (GetEventParameter(event,kEventParamDirectObject,typeEventHotKeyID,NULL,sizeof(hot),NULL,&hot)
        !=noErr || hot.signature!=signature) return eventNotHandledErr;
    [(__bridge HJHost *)context hotkey:hot.id]; return noErr;
}

@implementation HJHost
- (void)note:(NSString *)message {
    _statusLine.title=message; _status.button.toolTip=message; _message.stringValue=message;
}
- (NSString *)bindingName {
    return mods[_mod] ? [NSString stringWithFormat:@"%@ + %@",ModNames()[_mod],KeyName(_key)] : KeyName(_key);
}
- (void)updateState {
    _pause.title=_paused ? @"恢复快捷键" : (_binding ? @"暂停快捷键" : @"重试注册快捷键");
    _keyInfo.stringValue=[NSString stringWithFormat:@"%@   %@",[self bindingName],
        _paused ? @"已暂停" : (_binding ? @"已启用" : @"未注册")];
    _recover.hidden=!_backup || _ownedVersion<0;
}
- (BOOL)registerKey:(NSInteger)index mod:(NSInteger)modIndex {
    if (!ShortcutAllowed(index,modIndex)) return NO;
    if ((!_binding && !_paused) || _key!=index || _mod!=modIndex) {
        if (!_handler || SystemShortcut(codes[index],mods[modIndex])) return NO;
        EventHotKeyID ident={signature,_bindingID+1}; EventHotKeyRef next=NULL;
        if (RegisterEventHotKey(codes[index],mods[modIndex],ident,GetApplicationEventTarget(),kEventHotKeyExclusive,&next)!=noErr) return NO;
        if (_paused) { UnregisterEventHotKey(next); _bindingID=ident.id; }
        else {
            if (_binding) UnregisterEventHotKey(_binding);
            _binding=next; _bindingID=ident.id;
        }
    }
    _key=index; _mod=modIndex; return YES;
}
- (NSMenuItem *)item:(NSString *)name action:(SEL)action menu:(NSMenu *)menu {
    NSMenuItem *item=[[NSMenuItem alloc] initWithTitle:name action:action keyEquivalent:@""];
    item.target=self; [menu addItem:item]; return item;
}
- (void)applicationDidFinishLaunching:(NSNotification *)notification {
    (void)notification;
    _ownedVersion=-1; _lastWrite=-1;
    NSUserDefaults *d=NSUserDefaults.standardUserDefaults;
    [d registerDefaults:@{@"key":@16,@"modifier":@0,@"phrases":@NO,@"copyOnly":@NO}];
    _key=[d integerForKey:@"key"]; _mod=[d integerForKey:@"modifier"];
    if (!ShortcutAllowed(_key,_mod)) { _key=16; _mod=0; }
    _phrases=[d boolForKey:@"phrases"]; _only=[d boolForKey:@"copyOnly"];
    _status=[[NSStatusBar systemStatusBar] statusItemWithLength:NSSquareStatusItemLength];
    _status.button.title=@"简";
    NSMenu *menu=[NSMenu new];
    _statusLine=[self item:@"就绪" action:NULL menu:menu]; _statusLine.enabled=NO;
    [menu addItem:NSMenuItem.separatorItem];
    [self item:@"设置与手动转换…" action:@selector(showSettings:) menu:menu];
    _pause=[self item:@"暂停快捷键" action:@selector(togglePause:) menu:menu];
    _recover=[self item:@"恢复上一次剪贴板" action:@selector(recover:) menu:menu];
    [self item:@"辅助功能授权…" action:@selector(permission:) menu:menu];
    [menu addItem:NSMenuItem.separatorItem];
    [self item:@"退出简键" action:@selector(quit:) menu:menu];
    _status.menu=menu;
    NSMenu *main=[NSMenu new]; NSMenuItem *appRoot=[NSMenuItem new]; [main addItem:appRoot];
    NSMenu *appMenu=[[NSMenu alloc] initWithTitle:@"简键"]; appRoot.submenu=appMenu;
    [appMenu addItemWithTitle:@"退出简键" action:@selector(terminate:) keyEquivalent:@"q"];
    NSMenuItem *editRoot=[NSMenuItem new]; [main addItem:editRoot];
    NSMenu *edit=[[NSMenu alloc] initWithTitle:@"编辑"]; editRoot.submenu=edit;
    NSArray *titles=@[@"撤销",@"剪切",@"复制",@"粘贴",@"全选"];
    NSArray *actions=@[@"undo:",@"cut:",@"copy:",@"paste:",@"selectAll:"];
    NSArray *keys=@[@"z",@"x",@"c",@"v",@"a"];
    for (NSUInteger i=0;i<titles.count;i++) [edit addItemWithTitle:titles[i] action:NSSelectorFromString(actions[i]) keyEquivalent:keys[i]];
    NSApp.mainMenu=main;
    EventTypeSpec spec={kEventClassKeyboard,kEventHotKeyPressed};
    BOOL ok=InstallApplicationEventHandler(&HandleKey,1,&spec,(__bridge void *)self,&_handler)==noErr
        && [self registerKey:_key mod:_mod];
    [NSDistributedNotificationCenter.defaultCenter addObserver:self selector:@selector(layoutChanged:)
        name:(__bridge NSString *)kTISNotifySelectedKeyboardInputSourceChanged object:nil];
    [self note:ok ? [NSString stringWithFormat:@"就绪 · %@",[self bindingName]] : @"快捷键已被占用，请在设置中更换。"];
    [self updateState];
}
- (void)layoutChanged:(NSNotification *)notification {
    (void)notification;
    if (mods[_mod]==cmdKey && !_paused) {
        if (_binding && !ShortcutAllowed(_key,_mod)) {
            UnregisterEventHotKey(_binding); _binding=NULL;
            [self note:@"当前键盘布局下，此组合用于系统操作。可在设置中更换。"];
        } else if (!_binding && [self registerKey:_key mod:_mod]) [self note:@"快捷键已启用。"];
    }
    if (_keyMenu) [self fillKeys:_keyMenu.selectedItem.tag];
    [self updateState];
}
- (void)applicationWillTerminate:(NSNotification *)n {
    (void)n;
    [NSDistributedNotificationCenter.defaultCenter removeObserver:self];
    [self stopRecording];
    [_timer invalidate]; if (_binding) UnregisterEventHotKey(_binding);
    if (_handler) RemoveEventHandler(_handler);
}
- (void)quit:(id)sender { (void)sender; [NSApp terminate:nil]; }
- (void)togglePause:(id)sender {
    (void)sender;
    if (_binding) { UnregisterEventHotKey(_binding); _binding=NULL; _paused=YES; }
    else { _paused=NO; [self registerKey:_key mod:_mod]; }
    [self note:_paused ? @"快捷转换已暂停。" : (_binding ? @"快捷键已启用。" : @"组合已被占用，请在设置中更换。")];
    [self updateState];
}
- (void)permission:(id)sender {
    (void)sender;
    NSDictionary *options=@{(__bridge NSString *)kAXTrustedCheckOptionPrompt:@YES};
    BOOL allowed=AXIsProcessTrustedWithOptions((__bridge CFDictionaryRef)options);
    [self note:allowed ? @"已获得辅助功能权限。" : @"在“隐私与安全性 → 辅助功能”中允许简键，再重试。"];
}
- (void)clearBackup { _backup=nil; _ownedVersion=-1; [self updateState]; }
- (BOOL)restoreNow {
    NSPasteboard *pb=NSPasteboard.generalPasteboard;
    if (!_backup || _ownedVersion<0 || pb.changeCount!=_ownedVersion) { [self clearBackup]; return NO; }
    NSInteger cleared=[pb clearContents];
    BOOL ok=!_backup.count || (pb.changeCount==cleared && [pb writeObjects:_backup]);
    if (ok) { _lastWrite=pb.changeCount; [self clearBackup]; }
    else if (pb.changeCount==cleared) _ownedVersion=cleared;
    else [self clearBackup];
    return ok;
}
- (void)recover:(id)sender {
    (void)sender;
    if (_phase!=HJIdle) return;
    BOOL ok=[self restoreNow]; [self note:ok ? @"原剪贴板已恢复。" : @"剪贴板已变化，或暂时无法恢复。"];
}
- (BOOL)writeText:(NSString *)text expected:(NSInteger)seq {
    NSPasteboard *pb=NSPasteboard.generalPasteboard;
    if (pb.changeCount!=seq) return NO;
    NSInteger cleared=[pb clearContents];
    _ownedVersion=cleared;
    if (pb.changeCount!=cleared || ![pb writeObjects:@[text]]) return NO;
    _ownedVersion=pb.changeCount; _lastWrite=_ownedVersion;
    return YES;
}
- (void)timerEvery:(NSTimeInterval)seconds {
    [_timer invalidate];
    _timer=[NSTimer timerWithTimeInterval:seconds target:self selector:@selector(tick:) userInfo:nil repeats:YES];
    [NSRunLoop.mainRunLoop addTimer:_timer forMode:NSRunLoopCommonModes];
}
- (void)finish:(NSString *)text {
    _phase=HJIdle; _target=nil; _converted=nil;
    [_timer invalidate]; _timer=nil; [self note:text]; [self updateState];
    HJSelection *pending=_queued; NSInteger version=_queuedVersion; _queued=nil;
    if (pending && !_paused && SameSelection(pending,Selection(YES)) &&
        (version==NSPasteboard.generalPasteboard.changeCount || _lastWrite==NSPasteboard.generalPasteboard.changeCount)) {
        [self start:pending];
    } else if (_backup && _ownedVersion>=0) [self timerEvery:0.75];
}
- (void)start:(HJSelection *)target {
    [_timer invalidate]; _timer=nil;
    _target=target;
    _copyThis=_only;
    _initialVersion=NSPasteboard.generalPasteboard.changeCount;
    if (_backup && _ownedVersion!=_initialVersion) [self clearBackup];
    _phase=HJRelease;
    [self applyToSelection];
}
- (void)hotkey:(UInt32)identifier {
    if (_paused || !_binding || identifier!=_bindingID) return;
    // Carbon consumes the already registered chord before the local key monitor.
    if (_recordMonitor && _window.isKeyWindow) {
        [self previewRecordedKey:_key mod:_mod]; return;
    }
    if (_window.isKeyWindow) return;
    if (!AXIsProcessTrusted()) { [self permission:nil]; return; }
    HJSelection *now=Selection(YES);
    if (!now.text.length) { if (_phase==HJIdle) [self note:@"请先选中文字。若应用未开放选区，可在菜单中手动转换。"]; return; }
    if (_phase!=HJIdle) {
        if (!SameSelection(now,_target)) { _queued=now; _queuedVersion=NSPasteboard.generalPasteboard.changeCount; }
        return;
    }
    [self start:now];
}
- (BOOL)shortcutReleased {
    return !CGEventSourceKeyState(kCGEventSourceStateCombinedSessionState,(CGKeyCode)codes[_key]) &&
        !(GetCurrentKeyModifiers() & (cmdKey|shiftKey|controlKey|optionKey));
}
- (void)applyToSelection {
    _converted=Convert(_target.text,_phrases);
    if (!_converted) { [self finish:@"转换失败，请检查应用中的词典文件。"]; return; }
    if (!_copyThis && [_converted isEqual:_target.text]) { [self finish:@"选区已经是简体。"]; return; }
    if (!SameSelection(_target,Selection(YES))) { [self finish:@"选区已改变，转换已取消。"]; return; }
    AXUIElementRef element=(__bridge AXUIElementRef)_target.element;
    Boolean settable=false;
    if (!_copyThis && AXUIElementIsAttributeSettable(element,kAXSelectedTextAttribute,&settable)==kAXErrorSuccess && settable) {
        AXError err=AXUIElementSetAttributeValue(element,kAXSelectedTextAttribute,(__bridge CFStringRef)_converted);
        if (err==kAXErrorSuccess) { [self finish:@"已替换选中文字。"]; return; }
        // A timed-out request can already have reached the editor.
        if (err!=kAXErrorAttributeUnsupported && err!=kAXErrorNotImplemented) {
            [self finish:@"应用未确认替换，请检查原文后再操作。"]; return;
        }
    }
    if (!_copyThis && ![self shortcutReleased]) {
        _deadline=NSProcessInfo.processInfo.systemUptime+2;
        [self timerEvery:0.02]; return;
    }
    [self publishConverted];
}
- (void)publishConverted {
    NSPasteboard *pb=NSPasteboard.generalPasteboard;
    if (pb.changeCount!=_initialVersion) { [self finish:@"剪贴板已更新，已保留新内容。"]; return; }
    NSArray *snapshot=(_backup && _ownedVersion==_initialVersion) ? _backup : Snapshot(pb,_initialVersion);
    if (!snapshot) { [self finish:@"剪贴板含文件或无法保留的格式，请使用手动转换。"]; return; }
    if (!SameSelection(_target,Selection(YES)) || pb.changeCount!=_initialVersion) {
        [self finish:@"选区或剪贴板已改变，本次已取消。"]; return;
    }
    // AX already supplied the selected text. Publishing once avoids a second
    // asynchronous copy, and keeps an earlier recoverable snapshot across pastes.
    _backup=snapshot;
    if (![self writeText:_converted expected:_initialVersion]) {
        [self restoreNow]; [self finish:@"剪贴板已改变或写入失败。"]; return;
    }
    if (_copyThis) { [self clearBackup]; [self finish:@"简体结果已复制。"]; return; }
    if (!SameSelection(_target,Selection(YES)) || pb.changeCount!=_ownedVersion ||
        !Chord(_target.pid,kVK_ANSI_V)) {
        [self restoreNow]; [self finish:@"未能发送粘贴，已取消本次转换。"]; return;
    }
    _phase=HJPaste; _deadline=NSProcessInfo.processInfo.systemUptime+1.5;
    [self timerEvery:0.1];
}
- (void)tick:(NSTimer *)timer {
    if (timer!=_timer) return;
    NSPasteboard *pb=NSPasteboard.generalPasteboard;
    NSTimeInterval now=NSProcessInfo.processInfo.systemUptime;
    if (_phase==HJIdle) {
        if (!_backup || _ownedVersion!=pb.changeCount) {
            [self clearBackup]; [_timer invalidate]; _timer=nil;
        }
        return;
    }
    if (_phase==HJRelease) {
        if ([self shortcutReleased]) [self publishConverted];
        else if (now>=_deadline) [self finish:@"请松开快捷键后重试。"];
        return;
    }
    if (_ownedVersion!=pb.changeCount) { [self clearBackup]; [self finish:@"已保留新复制的内容。"]; return; }
    HJSelection *after=Selection(NO);
    if (_target.hasRange && after.hasRange && SameElement(_target,after)) {
        CFIndex start=_target.range.location, length=(CFIndex)_converted.length;
        BOOL end=(after.range.location==start+length && after.range.length==0);
        BOOL selected=(after.range.location==start && after.range.length==length);
        if ((end||selected) && [_converted isEqual:TextForRange(after.element,CFRangeMake(start,length))]) {
            BOOL ok=[self restoreNow]; [self finish:ok ? @"已替换并恢复原剪贴板。" : @"文字已替换，可从菜单重试恢复剪贴板。"]; return;
        }
    }
    if (now>=_deadline) [self finish:@"已发送粘贴。原剪贴板可从菜单恢复，可继续转换其他选区。"];
}

- (NSButton *)button:(NSString *)title action:(SEL)action frame:(NSRect)frame view:(NSView *)view {
    NSButton *b=[NSButton buttonWithTitle:title target:self action:action];
    b.frame=frame; [view addSubview:b]; return b;
}
- (NSTextField *)label:(NSString *)title frame:(NSRect)frame view:(NSView *)view {
    NSTextField *l=[NSTextField labelWithString:title];
    l.frame=frame; [view addSubview:l]; return l;
}
- (void)fillKeys:(NSInteger)selected {
    [_keyMenu removeAllItems];
    NSInteger mod=_modMenu.indexOfSelectedItem;
    for (NSInteger i=0; i<KeyCount; i++) {
        if (!ShortcutAllowed(i,mod)) continue;
        [_keyMenu addItemWithTitle:KeyName(i)]; _keyMenu.lastItem.tag=i;
    }
    if (![_keyMenu selectItemWithTag:selected]) [_keyMenu selectItemWithTag:33]; /* F8 */
}
- (void)stopRecording {
    if (!_recordMonitor) return;
    [NSEvent removeMonitor:_recordMonitor]; _recordMonitor=nil;
    _recordButton.title=@"录入新快捷键…";
}
- (void)cancelRecording {
    [self stopRecording];
    [self note:@"已取消录入。"];
}
- (void)previewRecordedKey:(NSInteger)key mod:(NSInteger)mod {
    [self stopRecording];
    [_modMenu selectItemAtIndex:mod]; [self fillKeys:key];
    if (key==_key && mod==_mod) { [self note:@"这是当前快捷键。"]; return; }
    [self note:@"已录入。点“应用快捷键”保存。"];
}
- (NSEvent *)captureEvent:(NSEvent *)event {
    if (!_window.isKeyWindow || (event.window && event.window!=_window)) {
        [self cancelRecording]; return event;
    }
    if (event.type==NSEventTypeLeftMouseDown) {
        NSPoint point=[_recordButton convertPoint:event.locationInWindow fromView:nil];
        if (!NSPointInRect(point,_recordButton.bounds)) [self cancelRecording];
        return event;
    }
    if (event.isARepeat) return nil;
    if (event.keyCode==kVK_Escape) { [self cancelRecording]; return nil; }
    if (event.keyCode==kVK_Tab) { [self cancelRecording]; return event; }
    NSInteger key=FindShortcutIndex(codes,KeyCount,event.keyCode);
    UInt32 flags=CarbonModifiers(event.modifierFlags);
    NSInteger mod=FindShortcutIndex(mods,ModCount,flags);
    NSString *character=event.charactersIgnoringModifiers.lowercaseString;
    if (flags==cmdKey && (ReservedCommandKey(event.keyCode) ||
                          (character.length==1 && [@"cvxq" containsString:character])))
        [self note:@"Command+C、V、X、Q 留给复制、粘贴、剪切和退出。请换一个组合，Esc 可取消。"];
    else if (ShortcutAllowed(key,mod)) [self previewRecordedKey:key mod:mod];
    else [self note:@"请按修饰键加字母或数字，或 F1–F12。Esc 可取消。"];
    return nil;
}
- (void)recordKey:(id)sender {
    (void)sender;
    if (_recordMonitor) { [self cancelRecording]; return; }
    __weak HJHost *weakSelf=self;
    _recordMonitor=[NSEvent addLocalMonitorForEventsMatchingMask:NSEventMaskKeyDown|NSEventMaskLeftMouseDown
        handler:^NSEvent *(NSEvent *event) {
            HJHost *host=weakSelf;
            return host ? [host captureEvent:event] : event;
        }];
    if (!_recordMonitor) { [self note:@"无法开始录入，请使用下拉框选择组合。"]; return; }
    [_window makeFirstResponder:_recordButton];
    _recordButton.title=@"取消录入";
    [self note:@"请按下新快捷键，按 Esc 可取消。"];
}
- (void)windowDidResignKey:(NSNotification *)n {
    if (n.object==_window && _recordMonitor) [self cancelRecording];
}
- (void)changedMod:(id)sender {
    (void)sender; [self fillKeys:_keyMenu.selectedItem.tag];
    [self note:@"点“应用快捷键”后，新组合生效。"];
}
- (void)changedKey:(id)sender { (void)sender; [self note:@"点“应用快捷键”后，新组合生效。"]; }
- (void)applyKey:(id)sender {
    (void)sender;
    if (![self registerKey:_keyMenu.selectedItem.tag mod:_modMenu.indexOfSelectedItem]) {
        [_modMenu selectItemAtIndex:_mod]; [self fillKeys:_key];
        [self note:@"快捷键未更改。请换一个未被占用的组合。"]; return;
    }
    [NSUserDefaults.standardUserDefaults setInteger:_key forKey:@"key"];
    [NSUserDefaults.standardUserDefaults setInteger:_mod forKey:@"modifier"];
    [self note:@"快捷键已保存。"]; [self updateState];
}
- (void)options:(id)sender {
    (void)sender;
    _phrases=_phraseBox.state==NSControlStateValueOn; _only=_onlyBox.state==NSControlStateValueOn;
    [NSUserDefaults.standardUserDefaults setBool:_phrases forKey:@"phrases"];
    [NSUserDefaults.standardUserDefaults setBool:_only forKey:@"copyOnly"];
    BOOL pending=_modMenu.indexOfSelectedItem!=_mod || _keyMenu.selectedItem.tag!=_key;
    [self note:pending ? @"转换选项已保存；快捷键需另点“应用快捷键”。" : @"转换选项已保存。"];
}
- (void)manual:(id)sender {
    (void)sender;
    NSString *source=[_editor.string copy];
    if (!source.length) return;
    NSString *out=Convert(source,_phrases);
    if (!out) { [self note:@"转换失败，原文已保留。"]; return; }
    if ([out isEqual:source]) { [self note:@"文字已经是简体。"]; return; }
    NSRange all=NSMakeRange(0,source.length);
    if ([_editor shouldChangeTextInRange:all replacementString:out]) {
        [_editor.textStorage replaceCharactersInRange:all withString:out]; [_editor didChangeText];
        [_window makeFirstResponder:_editor]; [self note:@"已转换，按 Command+Z 可撤销。"];
    }
}
- (BOOL)copyDraft:(id)sender {
    (void)sender;
    if (_phase!=HJIdle || !_editor.string.length) { [self note:@"请稍后复制。"]; return NO; }
    NSPasteboard *pb=NSPasteboard.generalPasteboard;
    NSInteger version=pb.changeCount;
    [_timer invalidate]; _timer=nil; [self clearBackup];
    BOOL ok=[self writeText:_editor.string expected:version];
    [self clearBackup];
    if (ok) _draftDirty=NO;
    [self note:ok ? @"文字已复制。" : @"未能复制，请重试。"];
    return ok;
}
- (void)textDidChange:(NSNotification *)n {
    if (n.object!=_editor) return;
    BOOL filled=_editor.string.length>0;
    _draftDirty=filled; _manualButton.enabled=filled; _copyButton.enabled=filled;
}
- (void)showSettings:(id)sender {
    (void)sender;
    if (!_window) {
        _window=[[NSWindow alloc] initWithContentRect:NSMakeRect(0,0,570,450)
            styleMask:NSWindowStyleMaskTitled|NSWindowStyleMaskClosable|NSWindowStyleMaskMiniaturizable|NSWindowStyleMaskResizable
            backing:NSBackingStoreBuffered defer:NO];
        _window.title=@"简键 · 设置与手动转换"; _window.minSize=NSMakeSize(558,420);
        _window.releasedWhenClosed=NO; _window.delegate=self;
        NSView *v=_window.contentView;
        _keyInfo=[self label:@"" frame:NSMakeRect(20,410,370,20) view:v];
        _recordButton=[self button:@"录入新快捷键…" action:@selector(recordKey:) frame:NSMakeRect(399,405,142,28) view:v];
        _modMenu=[[NSPopUpButton alloc] initWithFrame:NSMakeRect(18,370,177,28) pullsDown:NO];
        [_modMenu addItemsWithTitles:ModNames()]; [_modMenu selectItemAtIndex:_mod];
        _modMenu.target=self; _modMenu.action=@selector(changedMod:); [v addSubview:_modMenu];
        _modMenu.accessibilityLabel=@"修饰键";
        _keyMenu=[[NSPopUpButton alloc] initWithFrame:NSMakeRect(200,370,80,28) pullsDown:NO];
        _keyMenu.target=self; _keyMenu.action=@selector(changedKey:); [v addSubview:_keyMenu];
        _keyMenu.accessibilityLabel=@"快捷键的按键";
        [self fillKeys:_key];
        [self button:@"应用快捷键" action:@selector(applyKey:) frame:NSMakeRect(286,370,108,28) view:v];
        [self button:@"辅助功能授权…" action:@selector(permission:) frame:NSMakeRect(399,370,142,28) view:v];
        _phraseBox=[NSButton checkboxWithTitle:@"同时转换台湾地区用词（如「軟體」→「软件」）" target:self action:@selector(options:)];
        _phraseBox.frame=NSMakeRect(20,335,520,22); _phraseBox.state=_phrases?NSControlStateValueOn:NSControlStateValueOff;
        _onlyBox=[NSButton checkboxWithTitle:@"快捷键只复制简体结果，保留原文" target:self action:@selector(options:)];
        _onlyBox.frame=NSMakeRect(20,307,520,22); _onlyBox.state=_only?NSControlStateValueOn:NSControlStateValueOff;
        [v addSubview:_phraseBox]; [v addSubview:_onlyBox];
        [self label:@"手动转换" frame:NSMakeRect(20,272,520,22) view:v];
        for (NSView *sub in v.subviews) sub.autoresizingMask=NSViewMinYMargin;
        NSScrollView *scroll=[[NSScrollView alloc] initWithFrame:NSMakeRect(20,91,530,173)];
        scroll.borderType=NSBezelBorder; scroll.hasVerticalScroller=YES;
        scroll.autoresizingMask=NSViewWidthSizable|NSViewHeightSizable;
        _editor=[[NSTextView alloc] initWithFrame:NSMakeRect(0,0,scroll.contentSize.width,scroll.contentSize.height)];
        _editor.richText=NO; _editor.allowsUndo=YES; _editor.delegate=self;
        _editor.verticallyResizable=YES; _editor.horizontallyResizable=NO;
        _editor.maxSize=NSMakeSize(CGFLOAT_MAX,CGFLOAT_MAX);
        _editor.textContainer.containerSize=NSMakeSize(scroll.contentSize.width,CGFLOAT_MAX);
        _editor.textContainer.widthTracksTextView=YES;
        _editor.autoresizingMask=NSViewWidthSizable; _editor.accessibilityLabel=@"手动转换文字";
        _editor.font=[NSFont systemFontOfSize:15]; scroll.documentView=_editor; [v addSubview:scroll];
        _manualButton=[self button:@"转为简体" action:@selector(manual:) frame:NSMakeRect(18,49,108,29) view:v];
        _copyButton=[self button:@"复制文字" action:@selector(copyDraft:) frame:NSMakeRect(135,49,106,29) view:v];
        _manualButton.enabled=NO; _copyButton.enabled=NO;
        _message=[self label:_statusLine.title frame:NSMakeRect(20,10,530,33) view:v];
        _message.autoresizingMask=NSViewWidthSizable; _message.maximumNumberOfLines=2;
        [_window center]; [self updateState];
    }
    [NSApp activateIgnoringOtherApps:YES]; [_window makeKeyAndOrderFront:nil];
}
- (BOOL)confirmDraft {
    if (!_draftDirty || !_editor.string.length) return YES;
    NSAlert *alert=[NSAlert new]; alert.messageText=@"关闭前要复制手动区的文字吗？";
    [alert addButtonWithTitle:@"继续编辑"]; [alert addButtonWithTitle:@"复制后关闭"]; [alert addButtonWithTitle:@"直接关闭"];
    NSModalResponse choice=alert.runModal;
    return choice==NSAlertThirdButtonReturn || (choice==NSAlertSecondButtonReturn && [self copyDraft:nil]);
}
- (BOOL)windowShouldClose:(NSWindow *)window { (void)window; [self stopRecording]; return [self confirmDraft]; }
- (void)windowWillClose:(NSNotification *)n {
    if (n.object!=_window) return;
    _editor.string=@""; [_editor.undoManager removeAllActions];
    _editor=nil; _manualButton=nil; _copyButton=nil; _phraseBox=nil; _onlyBox=nil; _keyMenu=nil;
    [self stopRecording]; _recordButton=nil;
    _modMenu=nil; _keyInfo=nil; _message=nil; _draftDirty=NO; _window=nil;
}
- (NSApplicationTerminateReply)applicationShouldTerminate:(NSApplication *)app {
    (void)app;
    if (![self confirmDraft]) return NSTerminateCancel;
    if (_phase!=HJIdle || (_backup && _ownedVersion==NSPasteboard.generalPasteboard.changeCount)) {
        NSAlert *alert=[NSAlert new]; alert.messageText=@"结束本次转换并退出？";
        alert.informativeText=@"可保留当前剪贴板内容，或在仍可恢复时恢复旧内容。";
        [alert addButtonWithTitle:@"取消"]; [alert addButtonWithTitle:@"保留当前内容并退出"];
        BOOL restorable=_backup && _ownedVersion>=0 && _ownedVersion==NSPasteboard.generalPasteboard.changeCount;
        if (restorable) [alert addButtonWithTitle:@"恢复并退出"];
        NSModalResponse reply=alert.runModal;
        if (reply==NSAlertFirstButtonReturn) return NSTerminateCancel;
        if (reply==NSAlertThirdButtonReturn && ![self restoreNow]) { [self note:@"未能恢复，请重试。"]; return NSTerminateCancel; }
    }
    return NSTerminateNow;
}
- (BOOL)applicationShouldHandleReopen:(NSApplication *)app hasVisibleWindows:(BOOL)visible {
    (void)app; (void)visible; [self showSettings:nil]; return YES;
}
@end

int main(int argc, const char **argv) {
    @autoreleasepool {
        if (argc==2 && strcmp(argv[1],"--self-test")==0) {
            return ShortcutSelfTest() && [Convert(@"頭髮乾了",NO) isEqual:@"头发干了"] &&
                   [Convert(@"滑鼠與軟體",YES) isEqual:@"鼠标与软件"] ? 0 : 1;
        }
        NSApplication *app=NSApplication.sharedApplication;
        [app setActivationPolicy:NSApplicationActivationPolicyAccessory];
        __attribute__((objc_precise_lifetime)) HJHost *delegate=[HJHost new]; app.delegate=delegate;
        [app run];
        (void)delegate;
    }
    return 0;
}
