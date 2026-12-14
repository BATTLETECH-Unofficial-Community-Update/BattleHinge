# Contributing

Thanks for helping. Contributions to this repository are accepted under its license (`LGPL-2.1`, see
[LICENSE](LICENSE)), the same terms everyone receives it under. There is no agreement to sign.

## Sign off your commits

Every commit carries a `Signed-off-by:` line certifying the [Developer Certificate of Origin](DCO.txt): that you wrote
the change, or otherwise have the right to submit it under this repository's license. Git adds the line for you:

```
git commit -s -m "fix: describe the change"
```

The name and email in the line must match the commit's author. To sign off commits you've already made on your branch:

```
git rebase --signoff main
git push --force-with-lease
```

The `DCO` check fails a pull request with an unsigned commit.

## Other people's work

If a change includes code or assets you didn't write, say where they come from and under what license, in the pull
request. Work from BATTLETECH itself (HBS or Paradox code, data or art) is not accepted unless the repository's README
says how that kind of material is handled.

Using AI tools is fine; you are responsible for what you submit, as with anything else you sign off.
