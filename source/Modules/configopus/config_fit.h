#ifndef CONFIG_FIT_H
#define CONFIG_FIT_H

// Layouts are written in characters of the window font, which scales them with the font but
// not with the length of a translation. A ConfigFit measures the labels of a window's layouts
// and stretches the layouts horizontally until the labels have room.

typedef struct _ConfigFit ConfigFit;

// Start measuring a window that is laid out with 'dims' on 'screen'
ConfigFit *config_fit_new(struct Screen *screen, const ConfigWindow *dims);
void config_fit_free(ConfigFit *fit);

// A layout that will be added to the window; add the one the window opens with first,
// the others (in any order) after it
BOOL config_fit_add_list(ConfigFit *fit, const ObjectDef *objects);

// An entry of a listview in the window: the list is widened until the entry is visible in full
void config_fit_add_text(ConfigFit *fit, UWORD gadgetid, const char *text);

// Work out the scale and build the layouts
void config_fit_calculate(ConfigFit *fit);

// The window's dimensions
const ConfigWindow *config_fit_window(ConfigFit *fit);

// The width the window has inside its border, with room for the labels
short config_fit_width(ConfigFit *fit);

// Dimensions with the fit's scale applied, for the smallest size the window may have
void config_fit_scale(ConfigFit *fit, ConfigWindow *dims);

// The layout to add to the window in place of 'objects'
const ObjectDef *config_fit_objects(ConfigFit *fit, const ObjectDef *objects);

#endif
