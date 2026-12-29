# Opening Bell

Opening Bell is a 64×32 RGB LED ticker that rotates through **stock / index quotes**, the **weather**, the day's **biggest movers**, a **world markets** screen
(which exchanges are open), a **clock** and **live scores** for your teams (NFL, NCAA football, MLB, NBA, NHL). One firmware does both. Each ticker is set up from a
settings page on its own WiFi network: open `http://ticker.local` on any phone or laptop.

<p align="center"><img src="photos/ticker-front.webp" alt="Opening Bell showing the S&amp;P 500" width="420"></p>

## Materials

What one ticker takes, as built:

| Item | Link | Notes |
|---|---|---|
| 64×32 RGB LED panel (Waveshare RGB-Matrix-P2.5-64×32) | [Amazon B0BRBGHFKQ](https://www.amazon.com/dp/B0BRBGHFKQ) | Comes with the HUB75 ribbon cable and power lead. |
| ESP32-S3-N16R8 dev board | [Amazon B0CKXJLP4B](https://www.amazon.com/dp/B0CKXJLP4B) | The controller. |
| 5 V USB-C power supply (optional) | [Amazon B0DPHHX2ZT](https://www.amazon.com/dp/B0DPHHX2ZT) | Any 5 V source works, as long as it supplies **3 A or more**. |
| 8× M3 screws: 4× 16 mm, 4× 8 mm | | To assemble the 3D-printed housing (below). |
| 3D-printed housing | [`enclosure/`](enclosure/) | Four parts, printed in PLA. |
| Hookup wire, solder, heat-shrink or tape | | To connect the ribbon to the board, and for the power and ground wires. |
| Multimeter (continuity mode) | | Not strictly needed, but it makes checking the wiring before power-up easy. |

## Housing

The housing has four parts:

- **Housing base:** screws to the back of the panel.
- **Housing backing:** covers the back of the housing base.
- **USB-C port piece:** fits around the board's USB-C jack, which sticks out a few millimetres.
- **Sleeve:** slides over everything so the whole ticker is cleanly covered.

<p align="center">
  <img src="photos/housing-angle.webp" alt="The finished ticker in its sleeve, showing the clock" width="48%">
  <img src="photos/housing-back.webp" alt="The back: the housing backing screwed on, with the USB-C port piece around the jack" width="48%">
</p>

The files are in [`enclosure/`](enclosure/):

| File | What it is |
|---|---|
| [`housing-base.stl`](enclosure/housing-base.stl) | The housing base, 158.6 × 79 × 25 mm. |
| [`housing-backing.stl`](enclosure/housing-backing.stl) | The housing backing, 158.6 × 79 × 1.5 mm. |
| [`usb-c-port.stl`](enclosure/usb-c-port.stl) | The USB-C port piece, 23 × 23 × 5 mm. |
| [`housing-sleeve.stl`](enclosure/housing-sleeve.stl) | The sleeve, 162.2 × 82.2 × 41 mm. |
| [`opening-bell-housing.3mf`](enclosure/opening-bell-housing.3mf) | All four parts in one file, to open in Bambu Studio, OrcaSlicer, PrusaSlicer and so on. |
| [`opening-bell-housing.step`](enclosure/opening-bell-housing.step) | The editable CAD source, for changing the design in Fusion, Onshape, FreeCAD, Shapr3D and so on. |

GitHub shows the STL files as 3D models you can rotate: click one to see it.

**Print settings used:** PLA, 0.4 mm nozzle, 0.2 mm layers, 6 walls, 25% infill, no supports. They were printed on a Bambu Lab P1S. The sleeve is the largest part, so the printer's bed needs to be at least 165 × 85 mm.

**Assembly:** 8× M3 screws: 4× 16 mm and 4× 8 mm.

## Hardware

| Part | Notes |
|---|---|
| **Panel:** Waveshare RGB-Matrix-P2.5-64×32 (Amazon B0BRBGHFKQ) | 160×80 mm, HUB75 input, 1/16 scan. Comes with a ribbon cable and power lead. |
| **Controller (gift build):** ESP32-S3-N16R8 dev board | 16 MB flash, 8 MB octal PSRAM. Jumper-wired to the panel (table below). Build env: `esp32s3_n16r8` (the default). |
| **Controller (alt):** Adafruit MatrixPortal S3 | Plugs straight onto the panel's HUB75 header, so there's no wiring. Build env: `matrixportal_s3`. |
| **Controller (alt):** any ESP32-WROOM dev board | Jumper-wired to the panel (table below). Build env: `esp32dev`. ESP32-C3 boards won't work. |
| **Power:** 5 V, **3 A or more** | At full white the panel draws about 2–3 A. The ESP32's USB port can't supply that, so feed the panel's power lead directly. |

### Wiring an ESP32-S3-N16R8 dev board (`esp32s3_n16r8`)

All of the signal pins are on the board's **left header** (the side labelled 4, 5, 6, 7, 15, 16…), so the wires stay in one bundle.
The panel's HUB75 **input** connector is the one whose arrows point away from it.

| HUB75 | S3 GPIO | | HUB75 | S3 GPIO |
|---|---|---|---|---|
| R1 | 4 | | A | 17 |
| G1 | 5 | | B | 18 |
| B1 | 6 | | C | 8 |
| R2 | 7 | | D | 9 |
| G2 | 15 | | E | leave unconnected (1/16-scan panel) |
| B2 | 16 | | LAT | 10 |
| CLK | 12 | | OE | 11 |
| GND | GND | | | |

On our panel, green and blue came out swapped with this wiring. `platformio.ini` corrects for it by exchanging the G and B pin numbers, so wire it exactly as the table shows. If green shows as blue on another panel, see Troubleshooting.

Tie the panel's 5 V supply ground to the board's GND. These pins steer clear of everything the N16R8 module reserves:

- **26–32:** flash
- **33–37:** octal PSRAM
- **0, 3, 45, 46:** boot strapping
- **19/20:** USB
- **43/44:** serial
- **38/48:** the on-board RGB LED

**USB ports:** most N16R8 boards have two USB-C ports. Use the one labelled **COM** or **UART** for uploading and the serial log. Power the board from the panel's 5 V supply (into the **5V** pin) once it's in the enclosure.

At boot the serial log prints `[board] ESP32-S3, flash 16 MB, PSRAM 8 MB`. If it reports PSRAM as 0 MB, the board isn't actually an N16R8. The ticker still works, because it doesn't need PSRAM.

### Wiring a plain ESP32 dev board (`esp32dev`)

The panel's HUB75 **input** connector is the one whose arrows point away from it.

| HUB75 | ESP32 GPIO | | HUB75 | ESP32 GPIO |
|---|---|---|---|---|
| R1 | 25 | | A | 23 |
| G1 | 26 | | B | 19 |
| B1 | 27 | | C | 5 |
| R2 | 14 | | D | 17 |
| G2 | 12 | | E | leave unconnected (1/16-scan panel) |
| B2 | 13 | | LAT | 4 |
| CLK | 16 | | OE | 15 |
| GND | GND | | | |

Tie the panel's 5 V supply ground to the ESP32's GND.

## Flashing

Install [PlatformIO](https://platformio.org/) (the VS Code extension or the `pio` CLI), then run:

```bash
pio run -e esp32s3_n16r8 -t upload
```

Or, for the other boards:

```bash
pio run -e matrixportal_s3 -t upload
```

```bash
pio run -e esp32dev -t upload
```

To watch the serial log:

```bash
pio device monitor
```

The settings page (`src/web/index.html`) is baked into the firmware, so one upload covers everything.

## First-time setup (what the recipient does)

1. Plug it in. The panel shows **"WiFi setup — Join WiFi network Ticker-Setup"**.
2. On a phone, join the `Ticker-Setup` WiFi network. A setup page pops up. Pick the home network and enter its password.
3. The ticker restarts, joins the network (a loading bar along the bottom brightens as it connects, sets its clock and loads data), and shows its address for a few seconds: `ticker.local` and its IP.
4. Open `http://ticker.local` (or the IP) to add stocks and teams.

Use **Device → Change WiFi network** to start over on a new network.

## The settings page

The page has two parts: **Screens**, one expandable card per kind of screen, and **Settings**, which apply to all of them.

**Screens.** Each card has an on/off switch and a one-line summary; tap it to open its settings. Drag a card by its grip (or focus the grip and use the arrow keys) to change the order the screens appear in on the ticker. The default order is Clock, Flight, Weather, Stocks, Biggest movers, World markets, World time, Games. The order is saved with the Save button.

**Previews.** An open card starts with a moving preview of that screen, drawn as round LEDs. The ticker draws the frames itself, with the same code that drives the panel (`POST /api/preview`), so it looks exactly like the real thing. It uses the settings on the page, saved or not, so a color or style shows there before you save. Like the panel, it holds each stock, weather screen or game, then slides to the next; the globe keeps turning and the movers tape keeps running. The ticker draws preview frames between its own (never during a slide), and only while a card is open and on screen, so the panel keeps its pace.

- **Clock:** the local time (12-hour, big digits) and the date, once per rotation. It updates while it's on screen when the minute changes. On holidays it dresses up (see *Holiday clocks* below). **Custom color** (off by default): when it's on, a small swatch appears beside the switch; tap it to open a color wheel in a little pop-up (tap outside it or press Escape to close). The time uses it, and the date and AM/PM use a dimmer shade of it. Off, the clock is the usual white time and gray date, and the color you picked is remembered for next time. While you drag, the ticker jumps to the clock and shows it in that color; it's saved when you let go, and **White** goes back to white. Holidays keep their own colors.
- **Stocks & indices:** add any Yahoo Finance symbol (`AAPL`, `SPY`, `^GSPC`, `BTC-USD`), one at a time or a whole list separated by commas, spaces or new lines; set a short label for the panel, and reorder. The list holds up to 100 (30 on a plain ESP32, which has less memory), and shows the first 10 until you tap **Show all**. Live prices show next to each symbol. The optional Finnhub API key (a backup stock source) is here too.
  - **Which stocks to show** (**All of them** by default): for a long list. **Only big moves** shows the stocks that have moved at least so much today (3% unless you change it), up, down or either. **Only the biggest moves** shows the few on your list that have moved the most, largest first. Star a stock (☆) to always show it. The change is the one on the panel, since the previous close. The stocks are picked each time the rotation comes around to them. When none fit, the other screens show without them; if there are no other screens, the biggest move shows. The rules are in `stockpick.h`, tested by `tools/test_stockpick.cpp`.
  - **At a time** (**All of them** by default): shows only a few stocks each time around, then the other screens, and carries on with the next few after that, so 100 stocks don't keep the weather waiting for ten minutes.
  - **Sparkline** (on by default): a small chart of the session in the top-right corner, green or red with a soft fill while the market is open and blue while it's closed, with yesterday's close as a dotted line when the price crossed it. Whatever part of the day has traded so far is stretched across its full width, and while the market is open the latest price, at its right end, flashes slowly (every 2 seconds) in full green or red, lifted a little toward white, whichever way the stock is going. While it's closed the line is steady blue, with nothing flashing. Off shows a blue moon while the market is closed instead.
  - **Sparkline style** (shown only with the sparkline on; **Small sparkline** by default): **Small sparkline** is the layout above, with the name, the price and the change on rows of their own and the sparkline in the corner. **Full-width sparkline** puts the name top-left and stacks the price and the signed change top-right, right-aligned in the same mid-sized number font (4×6: bigger than the small font, smaller than the regular one), which frees most of the screen (the bottom 16 rows, two rows below the change) for a full-width sparkline. It behaves like the Indices trend chart: stretched edge to edge, drawn in with the same easing, glow and flashing tip as the stock slides in, and blue (steady, nothing flashing) while the market is closed. When the name doesn't fit beside them, a price over 1,000 drops its cents (47,948); if that's not enough the name goes small (S&P500), then a price over 100 drops its cents. Full names and **% and $** work as in the other layout. Indices shown as **Indices trend** keep that view. With the sparkline off, stocks always use the stacked layout.
  - **Pre-market and after-hours** (off by default): prices keep coming from 4:00 AM to 8:00 PM New York time instead of only during the regular session (9:30 to 4:00). Outside the regular session the price is the latest pre-market or after-hours trade, with the change still measured from yesterday's close. The sparklines (both styles, and Indices trend) chart one part of the day at a time, like a phone's stock app: before the open, pre-market alone (blue); during the session, the session; after the close (and overnight), the day's session followed by after-hours, in blue fading in from the day's green or red across a quarter of the chart's width. The fill stays on (its blue part about 30% dimmer than the day's), and the latest price flashes blue. After 8:00 PM everything is steady blue as before. Indices don't trade outside the regular session, so they stop at the close. After-hours trading is thin, so prices can jump.
  - **Indices** (**Like stocks** by default): **Indices trend** shows each index (a symbol starting with `^`, such as `^GSPC` or `^DJI`) as a chart you can read at a glance. A chart of the session fills most of the screen, out to the panel's left, right and bottom edges, and always runs edge to edge: whatever part of the day has traded so far is stretched across the full width (the latest price at the right edge), so it looks the same at 7 AM as after the close. The prices are joined by a smooth curve (a monotone cubic) rather than straight lines, so a chart made of only a few prices early in the day has no sharp corners; the curve passes through every price and never goes past the day's high or low. A sharp move (more than 3 times the day's typical move between two prices) stays a straight line with a corner at each end, so a sudden drop or spike shows exactly where it started and stopped. 375 milliseconds after the index starts sliding in, the chart starts drawing itself (so it arrives already moving), and it draws itself from left to right, about 83% drawn just as the slide lands (so how long it takes follows **Scroll speed**: about 1.75 seconds at the default speed of 60, about 4.1 seconds at 31, never over 8 seconds): a brief gentle start, a quick sweep, then a long, steadily slowing glide onto the latest price (CSS `cubic-bezier(0.25, 0.1, 0.25, 1)`, the same as `ease`). The column being revealed fades in as it goes, so even the slowest parts move smoothly. Each column is drawn very bright, a brighter green or red line over a much stronger fill, and fades to its usual brightness over 1.4 seconds, so a glow follows the tip across. While the index is trading, a 2×2 dot in full-brightness green or red, lifted a little toward white (whichever way it's going, blue after hours) leads the line steadily while it draws, then flashes slowly (every 2 seconds) on the latest price once it's drawn, from that same full color down to nearly out. It's green when the index is up and red when it's down, with a soft fill underneath; while the market is closed it's blue with a dim blue fill, and nothing flashes. The fill (green, red or blue) is drawn at that strength, then, starting a second before the chart finishes (overlapping the glow's fade), dims about 30% in a wave that rolls from the left edge to the right over 1.8 seconds, on the same ease as the draw, and the line dims about 25% in the same wave, so a finished chart sits quieter. Yesterday's close is a dim, solid gray line that draws itself across along with the chart and shows through the fill, so you can see whether it's above or below at a glance. The index name sits top-left and the signed change top-right, in the same font on every index: the normal font only if every index fits beside its name, otherwise the small font. It's scaled to the day's high and low and the previous close. An index with no intraday prices (from the Finnhub backup) looks like a stock. With **% and $** on, the change slides over to the points and back during the turn, just like a stock's; full names run in the space left of the change.
  - **Show full names** (off by default): each stock starts on its symbol, which then runs left across its own spot to the full name and back, at the scroll speed (easing in and out at the ends): `NVDA`, then `NVIDIA`, then `NVDA` again, coming to rest where it started. It starts a second into the stock's turn, and the turn grows when needed so the name finishes with 1.5 seconds to spare. Names come from Yahoo Finance with legal endings dropped ("NVIDIA Corporation" shows as "NVIDIA", "Fortinet, Inc." as "Fortinet"). A name that matches the label, such as `S&P500` and "S&P 500", doesn't run. With the dollar change on too, the name runs first and the change slides in the rest of the turn (at least 3 seconds plus the slide).
  - **Show the dollar change too** (off by default): partway through each stock's turn on screen, the change slides over from the percentage to the dollar change (points for an index such as `^GSPC`). The slide stays inside the space the numbers already take up: the percentage leaves at its left edge and the dollar change comes in at its right. The slide is timed from the screen's rotation time, so it never runs while the screens themselves are scrolling:

    | 15% | percentage | slide | dollar change | 15% |
    |---|---|---|---|---|

    The first and last 15% are a buffer. The slide sits in the middle and moves at about the scroll speed, eased like a screen change, and the percentage and the dollar change split the rest equally. The slide is limited to half the time between the buffers, so with a short rotation time it moves faster.

    <img src="mockups/stock-change-swap.gif" alt="The S&amp;P 500 card: the change slides from 1.02% to 74.53 points" width="384">
- **Weather:** search for a city or ZIP code to set the location, and pick °F or °C. Until a location is set, there's no weather screen. Then:
  - **Now** (always shown): an icon for the current conditions, the temperature in big digits, and the condition in words underneath. A column on the right shows today's high (orange ▲) and low (blue ▼). After sunset it switches to tonight's low first, then tomorrow's high.
  - **Next hours** (optional): the current temperature on the left, and the next three 3-hour marks on the right (for example 12 PM, 3 PM, 6 PM), each with a small icon and temperature.
  - **3-day forecast** (optional): tomorrow and the two days after, each with an icon, the high (white) and the low (blue).

  Weather comes from [Open-Meteo](https://open-meteo.com) (free, no API key). The location search on the settings page also uses Open-Meteo, straight from your browser.
- **Biggest movers:** the US stocks moving the most today, up or down, as a tape that runs continuously across the panel. Only companies worth $10 billion or more are included. The list comes from Yahoo Finance's gainers, losers and most active lists, which are merged and ranked by the size of the move. It refreshes every 5 minutes while the NYSE is open and every 30 minutes when it's closed (plus right at the open), when it shows the last session. Pick a style and how many movers to show:
  - **Columns:** a "TOP MOVERS" card, then each stock as a column with its symbol, price, and change (green ▲ or red ▼), separated by dotted lines.
  - **Gainers over losers:** two tapes, the biggest gainers along the top and the biggest losers along the bottom (half of "How many" each). The bottom tape runs a little slower.

  The tape moves at the scroll speed setting and stays up for whole laps (at least the rotation time), so it always leaves on its first item. It speeds up gently after it lands and slows to a stop before it leaves (over a second each way); as the only screen, it just keeps running.

  ![Biggest movers](mockups/movers-panel.gif)
- **World markets:** one screen listing six exchanges (JPX, HKEX, SSE, XETRA, LSE, NYSE) with a green dot when open and a red dot when closed. It works from each exchange's hours, lunch breaks and daylight saving time, plus holidays: the NYSE's holiday rules are built in, and every exchange is also checked against Yahoo Finance's market-time feed every 15 minutes, which skips holidays (including lunar-calendar ones in Hong Kong and Shanghai) and knows early closes. Without internet, it falls back to the built-in hours and NYSE holidays. "Only while US markets are closed" hides it during NYSE trading hours.
  - **Style:** **Globe** (the default) shows a turning globe. **List** shows all six exchanges at once instead. About the globe:
    - It stops on New York, then London and Frankfurt, then Tokyo, Hong Kong and Shanghai, for 5 seconds each. At each stop the exchanges there fade in, as a dot on the globe and in a list beside it: an open exchange's dot pulses green, a closed one is steady blue.
    - The globe never stops, not even while it scrolls in or out: at a stop it drifts slowly east (2° a second), then the dots fade out and it speeds up toward the next stop, zooming out to the whole Earth on the way and back in as it lands. The speed rises and falls smoothly, timed so the land moves at an even pace across the panel even while the zoom slides the globe sideways. Shorter hops (New York to Europe) zoom out less.
    - The night side is shaded from the sun's real position, so the dark part is where it's night right now.
    - With all three regions, one pass takes about 28 seconds, so the screen stays up that long (or until the end of a later pass, if the rotation time is longer). It slides out as the globe starts turning back to New York, and slides in zoomed out and still turning, more gently than other screens.
    - Under Globe you can also set the **land** and **sea** color and brightness (by default dim white land and a dark sea, so only the land shows), whether closed exchanges are **blue or red**, which **markets** it stops at (a region with none chosen is skipped), and an **Outline**: a dim ring around the globe's edge (off by default).

    ![World markets globe, recorded from a ticker](mockups/markets-globe.gif)
- **World time** (off by default): the time in up to six places, picked from the standard GMT list (48 zones, from Hawaii to Auckland). Each place follows its own daylight saving rules, worked out on the ticker from the zone's rule (checked against the tz database for every half hour of 2026 and 2027). Amber means it's daytime there (6 AM to 6 PM), blue nighttime. Each place gets a label for the panel, which defaults to its short code (NYC, LON, TYO...). It starts with New York, London and Tokyo.
  - **Add a city:** search for any city (the same place search as Weather, run from your browser) to put its dot on that city rather than the zone's: Atlanta instead of New York, San Francisco instead of Los Angeles. The page finds its zone on the GMT list by checking that the UTC offset is the same every day for the next year (so daylight saving starts and ends on the same days); when several zones fit, the one whose city is nearest wins (Manila: Hong Kong). The label starts as a short form of the name (ATL, SF, RJ for Rio de Janeiro). A few places keep rules of their own that no zone on the list shares (Lord Howe Island, the Chatham Islands); for those it says so, and you can pick the nearest zone instead.
  - **Style:** **Globe** (the default) is the World markets globe, with the same land, sea and outline settings. It stops on your places from west to east, grouping places within 45° of longitude (up to two to a stop). Each stop shows its places as dots on the globe and lists them beside it: a dot and the label, then the time with A or P (AM or PM, shortened to fit beside the globe), both in the mid-sized 4×6 font, where M and N are easy to tell apart (a label longer than four letters doesn't fit at that size, so then the stop's labels use the small font). The globe tilts to face each stop's latitude, so Sydney or São Paulo show as well as London. **List** shows all of them at once under "WORLD TIME": up to three, one per row, with a dot, the label and the time with AM or PM; four to six, in two columns, the time itself amber or blue.
  - Next to World markets in the rotation, the two globes slide into each other, both turning.
- **Flight:** follow one flight, say someone you're picking up. It needs a free [Aviationstack](https://aviationstack.com) API key: paste it into the Flight card and tap **Save key**. The key goes straight to the ticker (its own file, `/flight.json`, not the settings) and is never sent back to the page or kept in this repo. Then enter the flight number (`B6515`, `UA 1234`, or the airline's three-letter code, `JBU515`) on the day it flies, when Aviationstack lists it.
  - **The screen:** the World markets globe (same land and sea settings, day and night shading), zoomed so the route spans about 24 pixels and turned to face its middle. The route is the great circle between the airports, bowed northward at least a little so even a short hop curves. It draws itself in with the charts' ease (starting 0.375 s after the screen lands, over 1.75 s): the part flown so far amber, the rest dim amber, hidden behind the globe's edge. A brighter band runs along the flown part as it draws, then sweeps from the origin to the plane every 3.5 seconds, each pixel fading back over 0.8 s. The origin is a gray dot and the destination green, each with a dark ring; the plane is a single pixel, white-hot while the line draws, then pulsing every 2 seconds between a deep orange (redder than the route's amber) and white-hot, never dimming. The land is drawn at 55% of its usual brightness on this screen, so the route and the plane stand out against it. The globe turns slowly all the while (the land drifts left about 0.68 px/s, as at a World time stop). Beside it, in the small font: the flight (`B6 515`), the route (`JFK › SJC`), the arrival time (green on time, amber 15 minutes late or more), which slides over to the time left (`1H 48M`) and back, and a 28-pixel progress bar, which fills to how far the flight has got on the same ease as the route, over 2.6 seconds, its tip pulsing like the plane (white-hot while it fills). Landed: `LANDED`, sliding to the landing time, with the bar green. Cancelled and diverted flights say so. The flight stays up at least 10 seconds, so the time left gets its turn.
  - **Where the plane is:** worked out from the time, between the departure (actual, else estimated, else scheduled) and the arrival (likewise). Not a live position, but close enough for a glance.
  - **Times** are in the ticker's own time zone (Settings). Aviationstack gives each airport's times in that airport's local time, so the ticker converts them with the airport's time zone rule (`src/tzrules.h`, every IANA zone, generated from the tz database by `tools/gen_tzrules.py`).
  - **Airports** are placed from `src/airports.h` (about 240 of the busiest, US and worldwide); one not listed is drawn at its time zone's main city.
  - **Lookups:** the free plan allows 100 a month, so the ticker checks only as often as the flight needs: two hours and half an hour before departure, every 15 minutes around departure, every 30 minutes in the air, every 15 then every 8 as it nears landing, and not at all once it has landed. That's about 15 to 25 a flight. It counts its own lookups (shown in the card) and slows down near the limit. The screen shows from when the flight is found until an hour after it lands; then the tracker forgets it. **Stop** forgets it sooner.
- **Games:** pick a league and search for teams. The ticker fetches the team list from ESPN (ESPN blocks browsers from fetching it directly), and to save time, your browser keeps a copy of each league's team list for a week. The college football list is large, so the first search takes a few seconds. The teams you pick are saved on the ticker itself and stay until you remove them, through restarts and firmware updates. "Celebrate scores" and "Only show live games while one is on" are here too.
  - **Show full team names** (off by default): each game starts on the team abbreviations, which then run across to the full names and back, both rows at once: `SF`, then "San Francisco 49ers", then `SF`. They run in the space left of the score or record, and the game's turn grows to fit. Not while a score is being celebrated.
  - **Which games show:** every game a watched team plays from **48 hours before it starts until 48 hours after it ends** by default; **Show games before they start** and **Keep finals after they end** set each side, from 12 to 72 hours. The ticker fetches as many days of ESPN scoreboards either side of today as the window reaches (refetched hourly). With the default, a team can have a recent final, a live game and its next game in the rotation at once (oldest first). ESPN doesn't say when a game ended, so the end is estimated from the start: 3½ hours for football, 3 for baseball, 2½ for basketball and hockey. Teams with no game in the window (off-season, or a week between NFL games) drop out of the rotation until one comes up. On the settings page, each team lists its games in the window.
  - **Celebrate scores:** when a watched team scores, the ticker jumps to that game:
    - **Border:** a dotted border flashes around the edge of the panel, green if your team scored and red if the opponent did. It always runs at full brightness, whatever the brightness setting.
    - **Football scores, baseball runs and hockey goals:** the scoring team's row also flashes in its team color for 5 seconds. Touchdowns get a faster border.
    - **Basketball:** only lead changes and the final buzzer get the effect, with a 3-second score blink.
    - **Afterwards** the new score stays yellow while the game holds for at least 10 seconds.

**Settings.**

- **Brightness:** the panel follows the slider as you drag and saves when you let go.
- **Night mode:** dim or switch the panel off between two hours.
- **Rotation:** how long each screen pauses, whether screens scroll to the next one (marquee) or switch instantly, and scroll speed.
- **Text:** **Text color** (off by default) recolors the text on every screen: white text takes the color, and gray details a dimmer shade of it. Colors that mean something stay as they are: green and red changes, open and closed markets, team colors and weather icons. The clock's own **Custom color**, and holiday clocks, win over it. Pick it from a color wheel like the clock's; a preview just below shows a few screens in it. **Bold text** makes letters thicker, for scores and prices or for all text.
- **Device:** time zone, device name (changes the `.local` address), startup message, restart, change WiFi network.
  - **Startup message:** the first line on the panel while the ticker starts up, `TICKER` unless you change it. Handy for a gift: put the recipient's name there, and change it any time later. Up to 15 characters; 10 or fewer show in the larger font. Leaving it blank goes back to `TICKER`.
- **Firmware:** automatic updates from GitHub (on by default), **Check now**, or upload a `firmware.bin` yourself. See *Updating gifted devices* below.
- **Opening Bell on GitHub:** the project's description, latest release (and whether this ticker runs it), recent changes, and links to the repository, release notes and issues. Your browser reads these from GitHub's public API.

## What the screens look like

```
Stock                     Football (live)           Baseball (live)
┌────────────────────┐    ┌────────────────────┐    ┌────────────────────┐
│S&P500             ☾│    │▌NE ▬            14 │    │▌NYY              3 │
│7,297.49            │    │▌LAC             10 │    │▌BOS              5 │
│▲ 1.60%             │    │Q3 4:32             │    │BOT 7           ◇   │
│                    │    │2nd & 9 NE 25       │    │2-1 ●●○       ◆   ◇ │
└────────────────────┘    └────────────────────┘    └────────────────────┘
```
`☾` = market closed (blue moon), `▌` = team color, `▬` = has the ball, `◆/◇` = runner on / empty base, `●` = outs.
Hockey shows the period and clock (`P2 8:14`, then `OT`, or `SO` for a shootout) with a stick-and-puck icon.
Before a game, the screen shows each team's record, the start time (`SUN 4:25P`), and the TV network.
After it, the screen shows `FINAL` with the losing score dimmed.

**Easing.** Everything that moves starts and stops gently, with no jolt: screens sliding to the next one, the dollar change, rolling numbers, full names and the movers tape. Slides follow a smootherstep curve (speed and acceleration both start and end at zero), which takes 15% longer than a steady move at the scroll speed, so their top speed stays about the same; the **Scroll speed** setting shows the eased time. Slides to and from the globe take 30% longer. Long runs (a full name, the tape) speed up and slow down at each end and keep a steady, readable pace in between (`easedRun` in `display.cpp`).

**Rolling numbers.** When a number changes while its screen is showing (the clock ticking over, a new stock price, a score, the temperature), the digits that changed roll into place like an odometer. They roll up when the number went up and down when it went down. The clock always rolls up, and a stock's percentage rolls the same way as its price. The roll takes 0.4 seconds (`ROLL_MS` in `main.cpp`).

![Rolling numbers](mockups/number-roll.gif)

**Holiday clocks.** On eight holidays the clock screen gets decorations. For 2 seconds after the clock appears they animate, then they hold still:

| Holiday | Look | Animation |
|---|---|---|
| New Year's Day | white time, confetti, "HAPPY NEW YEAR" in gold | fireworks burst, confetti falls, the words shimmer gold/orange |
| St Patrick's Day | green time, shamrocks | the shamrocks bob |
| Easter | pastel digits, two painted eggs | the eggs hop |
| Mother's Day | "MOTHER'S DAY" in pink | hearts float up |
| Father's Day | "FATHER'S DAY" in blue | none |
| July 4 | red/white/blue digits, two flags | red, blue and white fireworks burst, the flags wave |
| Thanksgiving | orange time, turkeys | leaves fall, the tail feathers flutter |
| Christmas | red/green digits, trees | the stars twinkle |

Only New Year's has decorations around the edge of the panel (its confetti).

Holidays that move are worked out each year from their rules: Easter with the Gregorian Easter calculation, Mother's Day on the 2nd Sunday of May, Father's Day on the 3rd Sunday of June, and Thanksgiving on the 4th Thursday of November. The designs are in `screens.cpp`; the dates are in `holidays.cpp`.

![Holiday clocks](mockups/holiday-clock-panel.gif)

## How it works

```
src/
  main.cpp        boot (WiFi → clock → web → data), screen rotation, night mode
  settings.*      the saved settings (/config.json on flash)
  data.*          shared data model + background fetch task (core 0)
  stocks.cpp      Yahoo Finance quotes, Finnhub fallback
  markets.cpp     which world exchanges are open: hours, lunch breaks, DST, NYSE holidays
  markets_fetch.cpp  Yahoo market-time feed (each exchange's next session, so holidays show)
  ota.*           automatic updates: checks GitHub releases, downloads and installs
  weather.*       Open-Meteo current conditions + forecasts, weather icons and text
  movers.*        biggest movers: Yahoo's gainers / losers / most active lists, large companies only
  holidays.*      which holiday it is (fixed dates and rule-based ones), for the clock
  sports.cpp      ESPN scoreboards (today's and by date) — all ESPN parsing lives here
  http_util.*     HTTPS GET that streams JSON through a filter (ESPN responses can be >1 MB)
  stockpick.h     which stocks take a turn on the panel
  openpolicy.h    when to check prices around the market's open
  netwatch.*      reconnects or restarts when the connection goes bad (the rules: netpolicy.h)
  display.*       drawing helpers over the HUB75 driver (fonts, colors, double buffering)
  screens.*       the stock / weather / clock / markets / game / message layouts
  globe.*         the world markets globe: timeline, sun position, globe drawing; the flight screen
  flight.*        the flight tracker: Aviationstack lookups, when to check, the saved flight (/flight.json)
  airports.h      where the flight tracker's airports are
  tzrules.h       every IANA time zone's rule (generated by tools/gen_tzrules.py)
  landmask.h      land / sea map for the globe (generated by tools/gen_landmask.py)
  web.*           settings page + JSON API
  preview.h       screen previews for the settings page (drawn on the display task)
  web/index.html  the settings page itself (plain HTML/CSS/JS, no build step)
```

**Data sources.** None needs an account, except the optional flight tracker. Yahoo and ESPN are unofficial APIs, so expect to patch one someday:

- **Scores:** ESPN's public site API (`site.api.espn.com/.../scoreboard`).
- **Quotes:** Yahoo Finance's spark endpoint (`query1.finance.yahoo.com/v7/finance/spark`), up to 20 symbols a request, and its chart endpoint (`/v8/finance/chart/...`) for any that one leaves out. A Finnhub key is an optional backup for plain stocks; it can't do indices.
- **Weather:** Open-Meteo's forecast API (`api.open-meteo.com/v1/forecast`), a documented free API.
- **Flights:** Aviationstack's flights API (`api.aviationstack.com/v1/flights`), with your own free key.

**Refresh rates.**

- **Stocks:** every 60 s while the market is open, every 30 min while it's closed, and right at each open (4:00 AM too with pre-market on), then every minute for 15 minutes. A symbol that fails is retried within 2 min. The timing rules are in `openpolicy.h`, tested by `tools/test_openpolicy.cpp`.
- **Biggest movers:** every 5 min while the NYSE is open, every 30 min while it's closed, and right at the open, then every minute for 5 minutes (2 min after a list fails).
- **Markets:** Yahoo market-time feed every 15 min (2 min after a failure); the open/closed dots themselves update from the clock on every rotation (on the globe, every frame).
- **Weather:** every 15 min (2 min after a failure).
- **Flight:** only as often as the tracked flight needs (see Flight above), about 15 to 25 lookups a flight.
- **Sports:** today's scoreboard every 20 s during a live game, 60 s when a game starts within 30 min, otherwise every 5 min. The scoreboards for the days before and after today that the game window reaches into (recent finals and upcoming games) once an hour.

The fetch task runs on its own core, so slow network calls never freeze the display.

### Staying online

The ESP32's WiFi library reconnects after most drops, but gives up after some, and can't tell when WiFi is up but nothing gets through. So the ticker also watches the connection itself (`netwatch.*`, with the rules in `netpolicy.h`):

- **WiFi down:** reconnects after a minute, then every minute.
- **WiFi up, but every request fails:** reconnects after 5 minutes, then every 5.
- **Still no good after 15 minutes, or the fetch task stuck for 10:** restarts. Each restart that doesn't help doubles the wait before the next (30 minutes, 1 hour, up to 8), so an internet outage doesn't restart it over and over.

WiFi power saving is off, so the settings page keeps answering. `tools/test_netpolicy.cpp` tests the rules against simulated outages.

## Updating gifted devices

**Automatic (the default).** Each ticker checks this repo's latest GitHub release every 6 hours, starting 3 minutes after it boots. When the release is newer than the firmware it runs, it downloads the build for its board, shows "Updating" with a progress bar, installs it and restarts, which takes about 30 seconds. Saved settings and WiFi are kept.

To ship an update:

1. Bump `FIRMWARE_VERSION` in `platformio.ini`, for example `0.4.2` to `0.4.3`.
2. Push to `main`.

The **Release firmware** GitHub Action (`.github/workflows/release.yml`) builds the firmware and publishes it as release `v0.4.3`, with `firmware-esp32s3_n16r8.bin` attached. A push that doesn't change the version doesn't make a release, so you can push work in progress freely.

On the settings page, **Firmware** shows the update status. **Check now** looks for an update right away and installs it even when automatic updates are off. The **Install updates automatically** switch turns the 6-hourly check off.

Only the `esp32s3_n16r8` build is published. A MatrixPortal or plain ESP32 ticker reports "no build for this board" and needs manual updates.

**From your own fork.** Anyone can fork this repo, change the ticker however they like, and have their ticker update from the fork instead:

1. Fork the repo on GitHub, then open the fork's **Actions** tab and turn workflows on (GitHub leaves them off in a new fork).
2. Make your changes, bump `FIRMWARE_VERSION` in `platformio.ini` and push to `main`. The same **Release firmware** action publishes a release in the fork.
3. On the ticker's settings page, under **Firmware → Update from**, type the fork as `owner/name` (or paste its GitHub link; forks of this repo are suggested as you type), then **Save to ticker**. The page checks that the fork has a release the ticker can install.

After you change **Update from**, the ticker installs that project's latest release at its next check (press **Check now** to do it right away), even if its version number is lower than what it runs. From then on it updates from there like it does from here. To go back, clear the field (or pick the original) and save. The ticker remembers which project its firmware came from, so switching back reinstalls the original's latest release. The **Opening Bell on GitHub** section follows the project you picked. Pick only a project you trust: the ticker runs whatever it releases. A fork's firmware needs to be 0.4.12 or later for its own **Update from** setting to exist.

**Manual.** Build with `pio run -e <env>`; the file lands at `.pio/build/<env>/firmware.bin`. On the settings page, use **Firmware → Update** to upload it. Tickers running firmware older than 0.4.2 have no automatic updates, so they need this once.

## Troubleshooting

| Symptom | Try |
|---|---|
| Panel stays black but the serial log looks fine | Add `-DPANEL_DRIVER_FM6126A` to `build_flags` (some panel batches use that driver chip). |
| Image shifted by a pixel or ghosting | In `display.cpp`, flip `cfg.clkphase` to `true`. |
| Colors swapped (e.g. green shows as blue, or red as blue) | In `platformio.ini`, swap the two affected pin numbers for your env, in both rows (e.g. `PIN_G1`/`PIN_B1` and `PIN_G2`/`PIN_B2`). Pure red, green and blue on the panel tell you which pair is swapped. |
| Sparkles, garbled pixels or wrong colors with jumper wires | Keep the wires short (under about 15 cm). The panel expects 5 V logic, and the S3 drives 3.3 V, which works on most panels but gets marginal over long wires. A 74HCT245 level-shifter board fixes it for good. |
| Random resets when the screen is bright | The power supply is too weak. Use 5 V / 3 A+ and lower the brightness. |
| `ticker.local` doesn't open (often on Android) | Use the IP shown on the panel at boot. |
| Prices are old: `OFFLINE` under the name (full-width sparkline), or an amber dot in the top-left corner | Fetches have been failing: for 10 minutes while the market's open (or since it opened), 75 while it's closed. The ticker reconnects by itself, then restarts if that doesn't help (see [Staying online](#staying-online)). If it keeps happening, move it closer to the router, and look at `rssi` in `/api/status` (below about -75 is weak). To see what went wrong, press the board's reset button rather than unplugging it (the log survives a reset but not a power cut), then look at `previousBoot` in `/api/status`. |
| Stocks stuck on "loading…" | Yahoo may be rate-limiting. Add a Finnhub key under Device. |

## Ideas / next up

- Team logos as tiny bitmaps
- Button support on the MatrixPortal (skip / pause / show IP)
