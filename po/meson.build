# Translations: one text domain, "slynx", for every slynx program (lib/slynx.h: _() and N_()).
#   ninja -C build slynx-pot        the texts out of the code (the files in POTFILES), into slynx.pot
#   msgmerge -N FILE.po slynx.pot   slynx.pot into a language's .po, without guesses (-N: no fuzzy ones)
# The languages are in LINGUAS. Whole files: de_DE, el_GR, en_GB (the code's own English), es_ES. en_US holds only what
# differs, the rest is the code's English.
i18n = import('i18n')
i18n.gettext('slynx',
  args : ['--keyword=_', '--keyword=N_', '--keyword=ngettext:1,2', '--keyword=sx_tr', '--from-code=UTF-8', '--add-comments=TRANSLATORS:',
          '--msgid-bugs-address='])

# msgfmt --check on every language: a translation whose %s, %d … don't match the English one stops
# the build, so it can never reach a printf (millerX's .mo hole, rizitis #5). check-po.py: another alphabet's
# letters, lost tabs and line ends, a missing text
msgfmt = find_program('msgfmt')
check_po = [import('python').find_installation(), files('check-po.py')]
whole = '--whole=' + meson.current_source_dir() / 'slynx.pot'
foreach lang : ['de_DE', 'el_GR', 'en_GB', 'en_US', 'es_ES']    # as in LINGUAS
  custom_target('check-' + lang, input : lang + '.po', output : lang + '.checked',
    command : [msgfmt, '--check', '-o', '@OUTPUT@', '@INPUT@'], build_by_default : true)
  custom_target('texts-' + lang, input : lang + '.po', output : lang + '.texts',
    command : [check_po, lang == 'en_US' ? '--complete' : whole, '@INPUT@', '@OUTPUT@'],
    depend_files : files('slynx.pot'), build_by_default : true)
endforeach
meson.add_install_script('remove-old.sh', get_option('prefix') / get_option('localedir'))

# the fun languages (extras/languages): built always, installed only with -Dfun_languages=true. A text with a fault is
# left out, slynx shows it in English (UK); they never stop the build
FUN = ['pirate', 'pirate-salty', 'wizard', 'wienerisch', 'lolcat', 'enterprise']
foreach lang : FUN
  custom_target('check-' + lang, input : '../extras/languages/' + lang + '.po', output : lang + '.mo',
    command : [check_po, '--fun', '@INPUT@', '@OUTPUT@'], build_by_default : true)
endforeach
if get_option('fun_languages')
  meson.add_install_script('install-fun-languages.sh', get_option('prefix') / get_option('localedir'),
                           meson.current_build_dir(), FUN)
endif
