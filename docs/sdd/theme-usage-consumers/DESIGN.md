# Package rows

The filter model’s currentRow commits the detail panel. The table uses the delegate’s primary, muted and secondary foregrounds. The badge accepts a foreground for both label and stroke, defaulting to its existing trust color. Checkbox state and package artwork remain independent.

## Local verification

InstalledPackagesViewTest covers origin labels, checkbox independence, filtering and model replacement. Both runtime styles passed.
