/*
 * SIM PIN: the owner types the SIM's PIN on the phone, and it goes to the modem once (drivers/board/s10_cp_sim.h, s10_cp=8).
 * Its own keys, not the system's keyboard, which learns and may keep what is typed. The digits are in one array, written to one
 * sysctl and wiped: never logged, stored, shown, nor put in an object of the system's.
 */
#import <UIKit/UIKit.h>
#include <errno.h>
#include <string.h>
#include <sys/sysctl.h>

@interface SimPin : UIResponder <UIApplicationDelegate>
@property (strong, nonatomic) UIWindow *window;
@end

@implementation SimPin {
	UILabel *_status, *_dots;
	UIStackView *_keys;
	UIButton *_unlock;
	NSString *_result;
	char _digits[8];
	unsigned _count;
}

- (void)forget
{
	memset_s(_digits, sizeof(_digits), 0, sizeof(_digits));
	_count = 0;
}

- (void)show
{
	uint32_t state = 0;
	size_t n = sizeof(state);
	BOOL there = sysctlbyname("kern.hakios.cp_sim", &state, &n, NULL, 0) == 0;
	unsigned door = state >> 24, tries = state >> 16 & 0xFF, lock = state >> 8 & 0xFF, key = state & 0xFF;
	BOOL seen = UIScreen.mainScreen.captured, open = door == 1 && !seen;

	if (!open && _count > 0) {
		[self forget];
	}
	if (!there) {
		_status.text = @"Le modem n'est pas prévu dans ce démarrage.";
	} else if (seen) {
		_status.text = @"L'écran est enregistré ou partagé : arrête-le avant de taper le PIN.";
	} else if (open) {
		_status.text = [NSString stringWithFormat:@"La SIM demande son PIN.\nEssais restants : %u.\nUn seul essai sera fait.", tries];
	} else if (door >= 2 && lock == 3) {
		_status.text = [NSString stringWithFormat:@"%@\nEssais restants selon la SIM : %u.", _result ?: @"L'essai de ce démarrage est utilisé.", tries];
	} else if (lock == 0 || lock == 0x82) {
		_status.text = @"La SIM est déverrouillée.";
	} else if (lock == 0x80) {
		_status.text = @"Pas de carte SIM.";
	} else if (lock == 3 && key != 1) {
		_status.text = @"La SIM ne demande pas son PIN (PUK ou bloquée) : rien ne sera essayé ici.";
	} else if (lock == 3 && tries != 0) {
		_status.text = [NSString stringWithFormat:@"Il ne reste que %u essai(s) : rien ne sera essayé ici.", tries];
	} else {
		_status.text = @"En attente du modem…";
	}
	_dots.text = [@"" stringByPaddingToLength:_count withString:@"●" startingAtIndex:0];
	_keys.userInteractionEnabled = open;
	_keys.alpha = open ? 1 : 0.3;
	_unlock.enabled = open && _count >= 4;
}

- (void)press:(UIButton *)key
{
	if (key.tag == 10) {
		[self forget];
	} else if (_count < sizeof(_digits)) {
		_digits[_count++] = (char)('0' + key.tag);
	}
	[self show];
}

- (void)unlock
{
	int error = sysctlbyname("kern.hakios.cp_pin", NULL, NULL, _digits, _count) == 0 ? 0 : errno;

	[self forget];
	_result = error == 0 ? @"PIN envoyé une fois." : [NSString stringWithFormat:@"PIN non envoyé (erreur %d).", error];
	[self show];
}

- (UIButton *)button:(NSString *)title tag:(NSInteger)tag action:(SEL)action
{
	UIButton *b = [UIButton buttonWithType:UIButtonTypeSystem];

	[b setTitle:title forState:UIControlStateNormal];
	b.titleLabel.font = [UIFont systemFontOfSize:32];
	b.tag = tag;
	[b addTarget:self action:action forControlEvents:UIControlEventTouchUpInside];
	return b;
}

- (BOOL)application:(UIApplication *)app didFinishLaunchingWithOptions:(NSDictionary *)options
{
	UIViewController *vc = [UIViewController new];
	UIStackView *all;
	static const int rows[4][3] = { { 1, 2, 3 }, { 4, 5, 6 }, { 7, 8, 9 }, { -1, 0, 10 } };

	vc.view.backgroundColor = UIColor.systemBackgroundColor;
	_status = [UILabel new];
	_status.numberOfLines = 0;
	_status.textAlignment = NSTextAlignmentCenter;
	_status.font = [UIFont systemFontOfSize:20];
	_dots = [UILabel new];
	_dots.textAlignment = NSTextAlignmentCenter;
	_dots.font = [UIFont systemFontOfSize:32];
	_keys = [UIStackView new];
	_keys.axis = UILayoutConstraintAxisVertical;
	_keys.distribution = UIStackViewDistributionFillEqually;
	for (int r = 0; r < 4; r++) {
		UIStackView *row = [UIStackView new];

		row.distribution = UIStackViewDistributionFillEqually;
		for (int c = 0; c < 3; c++) {
			int k = rows[r][c];
			UIButton *b = [self button:k == 10 ? @"Effacer" : k < 0 ? @"" : @(k).stringValue tag:k action:@selector(press:)];

			b.enabled = k >= 0;
			if (k == 10) {
				b.titleLabel.font = [UIFont systemFontOfSize:20];
			}
			[row addArrangedSubview:b];
		}
		[_keys addArrangedSubview:row];
	}
	_unlock = [self button:@"Déverrouiller la SIM" tag:0 action:@selector(unlock)];
	_unlock.titleLabel.font = [UIFont boldSystemFontOfSize:24];
	all = [[UIStackView alloc] initWithArrangedSubviews:@[ _status, _dots, _keys, _unlock ]];
	all.axis = UILayoutConstraintAxisVertical;
	all.spacing = 20;
	all.translatesAutoresizingMaskIntoConstraints = NO;
	[vc.view addSubview:all];
	UILayoutGuide *safe = vc.view.safeAreaLayoutGuide;
	[NSLayoutConstraint activateConstraints:@[
		[all.leadingAnchor constraintEqualToAnchor:safe.leadingAnchor constant:24],
		[all.trailingAnchor constraintEqualToAnchor:safe.trailingAnchor constant:-24],
		[all.centerYAnchor constraintEqualToAnchor:safe.centerYAnchor],
		[_dots.heightAnchor constraintEqualToConstant:40],
		[_keys.heightAnchor constraintEqualToConstant:300],
	]];
	self.window = [[UIWindow alloc] initWithFrame:UIScreen.mainScreen.bounds];
	self.window.rootViewController = vc;
	[self.window makeKeyAndVisible];
	[self show];
	[NSTimer scheduledTimerWithTimeInterval:1 target:self selector:@selector(show) userInfo:nil repeats:YES];
	return YES;
}

/* a switch to another app: the system keeps a picture of the screen */
- (void)applicationWillResignActive:(UIApplication *)app
{
	[self forget];
	[self show];
}
@end

int
main(int argc, char *argv[])
{
	@autoreleasepool {
		return UIApplicationMain(argc, argv, nil, NSStringFromClass([SimPin class]));
	}
}
