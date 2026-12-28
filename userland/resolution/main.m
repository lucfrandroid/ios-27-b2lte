/*
 * Résolution: the size iOS draws at, 828x1792 or 1242x2688, both stretched to the panel's 1440x3040. The kernel keeps the choice and
 * restarts the phone (kern.hakios.screen, drivers/board/usb_tools.c); init gives it to the display at the next start.
 */
#import <UIKit/UIKit.h>
#include <errno.h>
#include <string.h>
#include <sys/sysctl.h>

@interface Resolution : UITableViewController <UIApplicationDelegate>
@property (strong, nonatomic) UIWindow *window;
@end

@implementation Resolution {
	uint32_t _now;
}

static const struct { uint32_t width; const char *name, *what; } sizes[] = {
	{ 1242, "Élevée", "1242 × 2688, plus nette" },
	{ 828, "Faible", "828 × 1792, moins de travail pour le GPU" },
};

- (BOOL)application:(UIApplication *)app didFinishLaunchingWithOptions:(NSDictionary *)options
{
	size_t n = sizeof(_now);

	if (sysctlbyname("kern.hakios.screen", &_now, &n, NULL, 0) != 0) {
		_now = 0;
	}
	self.title = @"Résolution";
	self.window = [[UIWindow alloc] initWithFrame:UIScreen.mainScreen.bounds];
	self.window.rootViewController = [[UINavigationController alloc] initWithRootViewController:self];
	[self.window makeKeyAndVisible];
	return YES;
}

- (NSInteger)tableView:(UITableView *)table numberOfRowsInSection:(NSInteger)section
{
	return sizeof(sizes) / sizeof(sizes[0]);
}

- (NSString *)tableView:(UITableView *)table titleForFooterInSection:(NSInteger)section
{
	return _now != 0 ? @"Le choix est gardé. Le téléphone redémarre pour l'appliquer." : @"Cette version du système ne permet pas de changer la résolution.";
}

- (UITableViewCell *)tableView:(UITableView *)table cellForRowAtIndexPath:(NSIndexPath *)path
{
	UITableViewCell *cell = [[UITableViewCell alloc] initWithStyle:UITableViewCellStyleSubtitle reuseIdentifier:nil];

	cell.textLabel.text = @(sizes[path.row].name);
	cell.detailTextLabel.text = @(sizes[path.row].what);
	cell.accessoryType = sizes[path.row].width == _now ? UITableViewCellAccessoryCheckmark : UITableViewCellAccessoryNone;
	return cell;
}

- (void)say:(NSString *)title text:(NSString *)text then:(UIAlertAction *)action
{
	UIAlertController *alert = [UIAlertController alertControllerWithTitle:title message:text preferredStyle:UIAlertControllerStyleAlert];

	[alert addAction:[UIAlertAction actionWithTitle:action != nil ? @"Annuler" : @"OK" style:UIAlertActionStyleCancel handler:nil]];
	if (action != nil) {
		[alert addAction:action];
	}
	[self presentViewController:alert animated:YES completion:nil];
}

- (void)tableView:(UITableView *)table didSelectRowAtIndexPath:(NSIndexPath *)path
{
	uint32_t width = sizes[path.row].width;

	[table deselectRowAtIndexPath:path animated:YES];
	if (_now == 0 || width == _now) {
		return;
	}
	[self say:[NSString stringWithFormat:@"Résolution %@ ?", @(sizes[path.row].name).lowercaseString]
	    text:@"Le téléphone va redémarrer tout de suite."
	    then:[UIAlertAction actionWithTitle:@"Redémarrer" style:UIAlertActionStyleDefault handler:^(UIAlertAction *a) {
		if (sysctlbyname("kern.hakios.screen", NULL, NULL, (void *)&width, sizeof(width)) != 0) {
			[self say:@"Rien n'a changé" text:@(strerror(errno)) then:nil];
		}
	}]];
}
@end

int
main(int argc, char *argv[])
{
	@autoreleasepool {
		return UIApplicationMain(argc, argv, nil, NSStringFromClass([Resolution class]));
	}
}
