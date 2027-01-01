# Sourced in blood/: `kind` is what window/release makes, `feed` where the packed program looks for updates.
version=$(sed -n 's/^const VERSION: str = "\(.*\)"$/\1/p' cli.blood)
if [[ ${GITHUB_REF_TYPE:-} == tag ]]; then
    [[ $GITHUB_REF_NAME == "v$version" ]] || { echo "The tag is $GITHUB_REF_NAME, and this is version $version." >&2; exit 1; }
    kind=(--notes "../docs/releases/$version.md"); feed=()
else
    kind=(--trial "$version"); feed=(--test-feed "$TRIAL_FEED")
fi
