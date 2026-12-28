# Wardrobe Freedom translations

English and German are built into the mod. Select a language under **Pause → Wardrobe Freedom → General / Allgemein**. Reopen that page to refresh its translated labels. With an older VISE host, set `Language=en` or `Language=de` under `[General]` in `plugins/WardrobeFreedom.ini`.

The package also ships Spanish (`es`), French (`fr`), Italian (`it`), Brazilian Portuguese (`pt-br`) and Polish (`pl`) as translation files in this folder.

1. Copy `translation.lang.example` and name the copy for your language, for example `fr.lang`. Use lowercase letters and hyphens in the filename.
2. Change `language.name` to the name you want in the settings menu. Translate the text after each `=` and preserve the keys, keyboard shortcuts and any `~INPUT_…~` tokens. Save the file as UTF-8.
3. Place it in `plugins/WardrobeFreedom/Translations/` and restart the game. The mod discovers valid `.lang` files at startup. Choose the new entry in the language selector or enter its filename without `.lang` in the INI setting.

Missing text uses English, or German when overriding `de.lang`. An `en.lang` or `de.lang` file can customize a built-in language. Each file must have a unique `language.name` entry. Lines beginning with `#` or `;` are comments.
