# Translations: one text domain, "slynx", for every slynx program (lib/slynx.h: _() and N_()).
#   ninja -C build slynx-pot        the texts out of the code (the files in POTFILES), into slynx.pot
#   ninja -C build slynx-update-po  slynx.pot into every language's .po
# The languages that come with slynx are in LINGUAS (more go in po/extra later, built only when asked).
i18n = import('i18n')
i18n.gettext('slynx',
  args : ['--keyword=_', '--keyword=N_', '--keyword=ngettext:1,2', '--keyword=sx_tr', '--from-code=UTF-8', '--add-comments=TRANSLATORS:',
          '--msgid-bugs-address='])

# msgfmt --check on every language: a translation whose %s, %d … don't match the English one stops
# the build, so it can never reach a printf (millerX's .mo hole, rizitis #5)
msgfmt = find_program('msgfmt')
foreach lang : ['de', 'el', 'es']    # as in LINGUAS
  custom_target('check-' + lang, input : lang + '.po', output : lang + '.checked',
    command : [msgfmt, '--check', '-o', '@OUTPUT@', '@INPUT@'], build_by_default : true)
endforeach

# the fun languages (extras/languages): checked always, installed only with -Dfun_languages=true
FUN = ['pirate', 'pirate-salty', 'wizard', 'wienerisch', 'lolcat', 'enterprise']
foreach lang : FUN
  custom_target('check-' + lang, input : '../extras/languages/' + lang + '.po', output : lang + '.mo',
    command : [msgfmt, '--check', '-o', '@OUTPUT@', '@INPUT@'], build_by_default : true)
endforeach
if get_option('fun_languages')
  meson.add_install_script('install-fun-languages.sh', get_option('prefix') / get_option('localedir'),
                           meson.current_build_dir(), meson.project_source_root() / 'extras' / 'languages' / 'doc',
                           get_option('prefix') / get_option('datadir') / 'slynx' / 'doc', FUN)
endif
