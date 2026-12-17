HTML: https://myarc.dev/blog/windows-in-a-day/

[All posts](https://myarc.dev/blog/)

# A Windows build of myArc in a day, on Linux

December 12, 2026

[Mauricio Wolff](https://github.com/bitbonsai)4 min read

On Saturday morning I was pricing Windows servers to rent. The cheapest one big enough to build Chromium was €99 a month, and the faster ones went up to €259. Even cloud servers you turn off between builds still charge every month just to keep a 300 GB disk around.

Meanwhile, I already had a Linux computer sitting in my room with 700 GB of free space.

So I wondered... could I build the Windows version of **myArc** right there on Linux?

Less than six hours later, I had a working Windows build, and I still got through the fixes I had planned for **myArc** 1.0.

[![An emperor penguin standing on Antarctic ice with the four-color Windows logo on its chest, framed by storm clouds opening into golden light.](https://myarc.dev/blog/windows-in-a-day/ms-penguin.5df7e809d964.webp)](https://myarc.dev/blog/windows-in-a-day/ms-penguin.5df7e809d964.webp)

A Linux machine building a Windows browser.

I still can't get over how wild that is. A few months ago, building my own browser on top of Chromium (the open-source base behind Google Chrome) would sound crazy. Multiplatform, for Mac and Linux, would be insanity. Adding Windows on a Saturday would have sounded like a joke. One developer with today's AI models can now try things that used to take a whole engineering team.

## Building Windows on Linux

Windows had been sitting in my "maybe after 1.0" pile for weeks because I didn't want another monthly server bill.

Turns out Chromium already includes tools that let a Linux computer build a Windows app directly. The only thing I needed from Microsoft was its Windows development files. I started a small Windows 11 virtual machine on the same Linux box, packed those files into a 2.2 GB zip, and copied them over. Now I only open that virtual machine to run and test the finished app.

I expected days of broken code. The first build started just before 11 AM, and by 4:50 PM the Windows version of **myArc** was done, fixes and retries included. 😮

**myArc** needed very few changes, mostly small adjustments for how Windows handles file paths. One feature has to wait for later. Letting AI assistants control **myArc** works differently on Windows, so I'll build that part separately.

## How all of this fit into one Saturday

While the Windows build ran, I also finished the remaining **myArc** 1.0 work. Pressing `Cmd+Z` after closing a split-screen tab now brings both pages back side by side. Two windows that used to pile on top of each other after a crash stay separate. I also fixed a bug where Space colors disappeared when my Mac went into Battery Saver, and made it easier to edit colors in the Space Theme Picker with double-click and Delete.

I had four AI models open in separate windows, each helping with a different part of the day. **Gemini 4 Neon** helped coordinate the work and debug each Windows build error as it came up. **Astra 6.3** reviewed my code and caught real bugs in how **myArc** saves data after a crash before they ever made it into a release.

Claude Opus found the cause of that crash-relaunch bug in Chromium. DeepSeek Flash did the repetitive work, checking 318 third-party software licenses and comparing those Windows server prices in the first place.

I make every product call, review the changes, and test the browser myself. Going from a Saturday morning idea to a working build the same afternoon is something only possible now.

## What comes next for Windows

**myArc** 1.0 is launching on Mac and Linux first while both finish their final checks. Before I put a Windows download on the site, I want it to feel right on Windows, with native window controls, a signed installer, automatic updates, and AI assistant control working too.

The good news is the slow part is over. Now that the first full build is done, testing a small Windows change takes anywhere from a few seconds to a couple of minutes on the same Linux computer I already have, **for $0 a month**.

Building a real Chromium browser alone for three operating systems still feels a little odd, and it's going to be four soon. A friend asked if an iPadOS version was possible. After some thinking and brainstorming with Neon, I realized I can reuse the same Rust core (Profiles, Spaces) and sync it through a single iCloud `.json` file. It won't have AI assistant control, and of course it has to use WebKit. Still, having synced Profiles, the sidebar, and pins on iPad could be cool. Something other than Safari.

It's going to be built on my Linux development machine and tested in the simulator on the Mac mini in my cupboard, plus my oldie but goodie iPad M1. Man... those are the days for builders.
