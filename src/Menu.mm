// On-screen overlay menu for the Among Us iOS tweak. Floating button -> panel with tabs.
#import <UIKit/UIKit.h>
#import <QuartzCore/QuartzCore.h>
#include <string>
#include <vector>
#include "features.h"

static UIWindow *AMKeyWindow(void) {
    for (UIScene *sc in UIApplication.sharedApplication.connectedScenes) {
        if (![sc isKindOfClass:UIWindowScene.class]) continue;
        UIWindowScene *ws = (UIWindowScene *)sc;
        for (UIWindow *w in ws.windows) if (w.isKeyWindow) return w;
        if (ws.windows.firstObject) return ws.windows.firstObject;
    }
    return nil;
}
static UIViewController *AMTopVC(void) {
    UIViewController *vc = AMKeyWindow().rootViewController;
    while (vc.presentedViewController) vc = vc.presentedViewController;
    return vc;
}

@interface AMPanel : UIView <UITableViewDataSource, UITableViewDelegate> {
    UITableView *_table;
    UILabel *_cat, *_status;
    std::vector<std::string> _cats;
    std::vector<int> _rows;  // indices into am_items() for the current tab
    NSInteger _tab;
}
- (void)reloadTab;
- (void)refreshStatus;
@end

@implementation AMPanel
- (instancetype)initWithFrame:(CGRect)f {
    if (!(self = [super initWithFrame:f])) return nil;
    self.backgroundColor = [UIColor colorWithWhite:0.06 alpha:0.92];
    self.layer.cornerRadius = 14;
    self.layer.borderWidth = 1;
    self.layer.borderColor = [UIColor colorWithWhite:1 alpha:0.15].CGColor;
    self.clipsToBounds = YES;

    for (auto &it : am_items()) {
        bool seen = false;
        for (auto &c : _cats) if (c == it.cat) seen = true;
        if (!seen) _cats.push_back(it.cat);
    }
    CGFloat w = f.size.width;
    UIButton *prev = [UIButton buttonWithType:UIButtonTypeSystem];
    prev.frame = CGRectMake(0, 0, 44, 40);
    [prev setTitle:@"‹" forState:UIControlStateNormal];
    prev.titleLabel.font = [UIFont systemFontOfSize:26];
    [prev addTarget:self action:@selector(prevTab) forControlEvents:UIControlEventTouchUpInside];
    UIButton *next = [UIButton buttonWithType:UIButtonTypeSystem];
    next.frame = CGRectMake(w - 44, 0, 44, 40);
    [next setTitle:@"›" forState:UIControlStateNormal];
    next.titleLabel.font = [UIFont systemFontOfSize:26];
    [next addTarget:self action:@selector(nextTab) forControlEvents:UIControlEventTouchUpInside];
    _cat = [[UILabel alloc] initWithFrame:CGRectMake(44, 0, w - 88, 40)];
    _cat.textAlignment = NSTextAlignmentCenter;
    _cat.textColor = UIColor.whiteColor;
    _cat.font = [UIFont boldSystemFontOfSize:16];
    _table = [[UITableView alloc] initWithFrame:CGRectMake(0, 40, w, f.size.height - 40 - 24) style:UITableViewStylePlain];
    _table.backgroundColor = UIColor.clearColor;
    _table.separatorColor = [UIColor colorWithWhite:1 alpha:0.1];
    _table.dataSource = self;
    _table.delegate = self;
    _status = [[UILabel alloc] initWithFrame:CGRectMake(8, f.size.height - 24, w - 16, 24)];
    _status.textColor = [UIColor colorWithWhite:0.7 alpha:1];
    _status.font = [UIFont systemFontOfSize:11];
    for (UIView *v in @[prev, next, _cat, _table, _status]) [self addSubview:v];
    [self reloadTab];
    return self;
}
- (void)reloadTab {
    if (_cats.empty()) return;
    _tab = (_tab + (NSInteger)_cats.size()) % (NSInteger)_cats.size();
    _cat.text = [NSString stringWithUTF8String:_cats[_tab].c_str()];
    _rows.clear();
    auto &items = am_items();
    for (int i = 0; i < (int)items.size(); i++) if (items[i].cat == _cats[_tab]) _rows.push_back(i);
    [_table reloadData];
}
- (void)prevTab { _tab--; [self reloadTab]; }
- (void)nextTab { _tab++; [self reloadTab]; }
- (void)refreshStatus { _status.text = [NSString stringWithUTF8String:am_status().c_str()]; }

- (NSInteger)tableView:(UITableView *)t numberOfRowsInSection:(NSInteger)s { return (NSInteger)_rows.size(); }
- (UITableViewCell *)tableView:(UITableView *)t cellForRowAtIndexPath:(NSIndexPath *)ip {
    UITableViewCell *c = [t dequeueReusableCellWithIdentifier:@"c"];
    if (!c) c = [[UITableViewCell alloc] initWithStyle:UITableViewCellStyleDefault reuseIdentifier:@"c"];
    c.backgroundColor = UIColor.clearColor;
    c.textLabel.textColor = UIColor.whiteColor;
    c.textLabel.font = [UIFont systemFontOfSize:14];
    c.accessoryView = nil;
    c.selectionStyle = UITableViewCellSelectionStyleDefault;
    int idx = _rows[ip.row];
    Item &it = am_items()[idx];
    NSString *name = [NSString stringWithUTF8String:it.name.c_str()];
    switch (it.kind) {
        case K_TOGGLE: {
            c.textLabel.text = name;
            UISwitch *sw = [UISwitch new];
            sw.on = *it.flag;
            sw.tag = idx;
            sw.transform = CGAffineTransformMakeScale(0.8, 0.8);
            [sw addTarget:self action:@selector(flip:) forControlEvents:UIControlEventValueChanged];
            c.accessoryView = sw;
            c.selectionStyle = UITableViewCellSelectionStyleNone;
            break;
        }
        case K_ACTION: c.textLabel.text = [@"▶  " stringByAppendingString:name]; break;
        case K_TEXT: c.textLabel.text = [@"✎  " stringByAppendingString:name]; break;
        case K_PICK: {
            std::string v = it.opts.empty() ? "-" : it.opts[it.sel % it.opts.size()];
            c.textLabel.text = [NSString stringWithFormat:@"%@: %s  ⟳", name, v.c_str()];
            break;
        }
    }
    return c;
}
- (void)flip:(UISwitch *)sw { *am_items()[sw.tag].flag = sw.on; }

- (void)tableView:(UITableView *)t didSelectRowAtIndexPath:(NSIndexPath *)ip {
    [t deselectRowAtIndexPath:ip animated:YES];
    int idx = _rows[ip.row];
    Item &it = am_items()[idx];
    switch (it.kind) {
        case K_ACTION: if (it.act) it.act(); break;
        case K_PICK: {
            bool placeholder = it.opts.size() == 1 && it.opts[0] == "(tap to load)";
            if (it.refresh) it.refresh();
            if (!it.opts.empty() && !placeholder) it.sel = (it.sel + 1) % (int)it.opts.size();
            if (it.onPick) it.onPick(it.sel);
            [t reloadRowsAtIndexPaths:@[ ip ] withRowAnimation:UITableViewRowAnimationNone];
            break;
        }
        case K_TEXT: {
            UIAlertController *a = [UIAlertController alertControllerWithTitle:[NSString stringWithUTF8String:it.name.c_str()]
                                                                       message:nil
                                                                preferredStyle:UIAlertControllerStyleAlert];
            [a addTextFieldWithConfigurationHandler:nil];
            std::function<void(const std::string &)> fn = it.actText;
            [a addAction:[UIAlertAction actionWithTitle:@"Cancel" style:UIAlertActionStyleCancel handler:nil]];
            [a addAction:[UIAlertAction actionWithTitle:@"OK" style:UIAlertActionStyleDefault handler:^(UIAlertAction *x) {
                NSString *s = a.textFields.firstObject.text ?: @"";
                if (fn) fn(std::string(s.UTF8String));
            }]];
            [AMTopVC() presentViewController:a animated:YES completion:nil];
            break;
        }
        default: break;
    }
}
@end

// ---------------------------------------------------------------- bootstrap
@interface AMDriver : NSObject {
    AMPanel *_panel;
    UIButton *_btn;
    int _n;
}
- (void)start;
@end

@implementation AMDriver
- (void)start {
    UIWindow *w = AMKeyWindow();
    if (!w || !w.rootViewController) {
        [self performSelector:@selector(start) withObject:nil afterDelay:2.0];
        return;
    }
    am_init();
    UIView *host = w.rootViewController.view;
    CGSize sz = host.bounds.size;
    CGFloat pw = MIN(sz.width - 24, 340), ph = MIN(sz.height - 120, 380);
    _panel = [[AMPanel alloc] initWithFrame:CGRectMake(12, 70, pw, ph)];
    _panel.hidden = YES;
    _btn = [UIButton buttonWithType:UIButtonTypeCustom];
    _btn.frame = CGRectMake(12, 20, 44, 44);
    _btn.backgroundColor = [UIColor colorWithRed:0.8 green:0.1 blue:0.1 alpha:0.85];
    _btn.layer.cornerRadius = 22;
    [_btn setTitle:@"☰" forState:UIControlStateNormal];
    [_btn addTarget:self action:@selector(toggle) forControlEvents:UIControlEventTouchUpInside];
    [_btn addGestureRecognizer:[[UIPanGestureRecognizer alloc] initWithTarget:self action:@selector(drag:)]];
    [host addSubview:_panel];
    [host addSubview:_btn];
    CADisplayLink *dl = [CADisplayLink displayLinkWithTarget:self selector:@selector(frame)];
    dl.preferredFramesPerSecond = 20;
    [dl addToRunLoop:NSRunLoop.mainRunLoop forMode:NSRunLoopCommonModes];
}
- (void)toggle {
    _panel.hidden = !_panel.hidden;
    if (!_panel.hidden) { [_panel reloadTab]; [_panel.superview bringSubviewToFront:_panel]; [_btn.superview bringSubviewToFront:_btn]; }
}
- (void)drag:(UIPanGestureRecognizer *)g {
    CGPoint p = [g translationInView:_btn.superview];
    _btn.center = CGPointMake(_btn.center.x + p.x, _btn.center.y + p.y);
    _panel.frame = CGRectMake(_btn.frame.origin.x, CGRectGetMaxY(_btn.frame) + 6, _panel.frame.size.width, _panel.frame.size.height);
    [g setTranslation:CGPointZero inView:_btn.superview];
}
- (void)frame {
    am_tick();
    if ((++_n % 10 == 0) && !_panel.hidden) [_panel refreshStatus];
}
@end

static AMDriver *gDriver;
__attribute__((constructor)) static void AMLoad(void) {
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(6 * NSEC_PER_SEC)), dispatch_get_main_queue(), ^{
        gDriver = [AMDriver new];
        [gDriver start];
    });
}
