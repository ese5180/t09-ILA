# ESE5180: IoT Venture

**Team Number:** 9

**Team Name:** ILA

| Team Member Name | Email Address |
|------------------|---------------|
| Amy Luo | amyluo@engineering.upenn.edu |
| Lori Brown | blor@engineering.upenn.edu |
| Ishani Wadhwa | wadhwai@engineering.upenn.edu |

**GitHub Repository URL:**  
https://github.com/aluo13/t09-ILA

## Concept Development

### Product Function

Mobile phones often undermine the social and cultural experiences they are meant to support, distracting users in spaces such as museums, theaters, and community gatherings. Our system combines a physical opt-in interaction with BLE-based proximity detection and a screenless handheld device that allows visitors to interact with and save nearby exhibits without using their phones, while Museum Mode limits distracting applications and preserves essential phone functions. This enables each space to shape phone use around the experience it wants to create while allowing visitors to engage digitally without returning to their screens.

### Target Market & Demographics

#### Who will be using your product?

1. Primary users: Museum visitors who want to remain engaged with the physical experience while minimizing unnecessary phone distractions.
2. Administrative users: Museum staff responsible for visitor or digital experience, who configure Museum Mode and manage exhibit information and deployed devices.

#### Who will be purchasing your product?

1. Primary customers: U.S. museums and cultural institutions, particularly visitor-experience, digital-experience, and operations teams.
2. Potential secondary markets: Galleries, historical sites, theaters, libraries, universities, and other cultural spaces seeking to reduce visitor phone use while preserving digital interaction.
3. Potential B2B pricing model: One-time hardware/setup fee for handheld devices and exhibit infrastructure plus a recurring software/device-management subscription.

#### Where in the world (or space!) would you deploy your product?

1. Primary deployment: U.S. museums, initially concentrating on museums in major Northeast metropolitan cities (e.g., Philadelphia, New York City, Baltimore, Boston, and Washington, DC).
2. BLE beacons would be installed near individual artworks or exhibit zones. Screenless handheld devices would be distributed to participating visitors at museum entry and returned at the end of the visit.
3. NFC at the museum entrance would provide a deliberate physical interaction for activating Museum Mode on the visitor's phone.

#### How large is the market you’re targeting, in US dollars?

1. **TAM: ~$82.5M**
   - ~33,000 estimated U.S. museums × ~$2,500 estimated first-year revenue per museum
   - *$2,500 remains a preliminary pricing assumption and will be refined following BOM, software-cost, stakeholder, and pricing analysis. In particular, the addition of visitor handheld devices may materially change expected per-museum hardware costs.*

2. **SAM: ~$2.83M**
   - ~1,130 AAM-accredited museums × ~$2,500 estimated first-year revenue per museum
   - *Accreditation is used as an initial proxy for established institutions with formal operations, visitor-experience infrastructure, and greater capacity to adopt new technology.*

#### How much of that market do you expect to capture, in US dollars?

1. **SOM: ~$25K–$50K in initial first-year customer revenue**
2. Initial geographic focus: major Northeast metropolitan cities (e.g., Philadelphia, New York City, Baltimore, Boston, and Washington, DC), followed by expansion into additional U.S. markets after validating demand.
3. Initial assumption: 10–20 museums × ~$2,500 estimated first-year revenue.
4. *SOM will be revised as the per-museum hardware model and expected number of handheld devices/beacons are defined.*

#### What competitors are already in the space?

1. **Brick**
   - Personal physical device that lets users manually activate app-blocking modes.
   - Differentiation: Brick focuses on individual app blocking; our system is designed around a museum experience and provides a dedicated screenless interface for interacting with physical exhibits while the visitor's phone remains put away.

2. **Yondr**
   - Creates phone-free environments by physically securing visitors' phones in locking pouches.
   - Differentiation: Yondr removes access to the phone altogether; our system reduces distracting phone use while preserving essential functionality and providing a separate physical interface for digital interaction with the museum.

3. **Traditional museum audio guides / handheld guides**
   - Provide museum-specific information through dedicated visitor devices.
   - Differentiation: our handheld is designed to be screenless and context-aware, using BLE proximity to identify nearby exhibits and allowing lightweight interactions such as saving an artwork for later exploration rather than recreating a phone-based interface.

4. **Core differentiation**
   - Screenless, context-aware visitor interface.
   - BLE-based identification of nearby exhibits.
   - Physical interaction with exhibits without requiring visitors to retrieve their phones.
   - Ability to save exhibits during the visit for later exploration.
   - Integration with Museum Mode to reduce distracting phone use while preserving essential functionality.

### Stakeholders

1. Contacted; awaiting responses: Philadelphia Museum of Art, The Barnes Foundation, Penn Museum, and Kimmel Center for the Performing Arts.
2. Informal conversations with four Penn students/classmates indicated interest in the concept and provided initial feedback on potential use cases.

### System-Level Diagrams

![System-Level Diagrams](systemdiagram.png)

The system consists of three primary components:

1. **Visitor phone**
   - Uses NFC to activate Museum Mode.
   - Applies venue-defined phone restrictions while preserving essential functions.
   - Receives saved exhibit information for post-visit exploration.

2. **Screenless handheld device**
   - Contains a BLE-capable MCU running Zephyr.
   - Continuously scans for exhibit BLE beacons.
   - Determines the nearest exhibit using received BLE signal information.
   - Accepts physical button input from the visitor.
   - Stores selected Exhibit_IDs during the visit.
   - Transfers saved exhibit information for later access.

3. **Exhibit BLE beacons**
   - Installed near individual artworks or exhibit zones.
   - Periodically broadcast a unique Exhibit_ID.
   - Allow the handheld device to determine which exhibit the visitor is currently near.

### Security Requirements Specification

##### Overview

The security system shall ensure that museum devices and exhibit identifiers used by the system can be trusted, that visitor interactions cannot be modified or spoofed during communication, and that only authorized firmware is executed on managed devices.

##### Definitions / Abbreviations

N/A at the moment.

##### Functionality

| ID | Description |
|----|-------------|
| SEC-01 | The handheld device shall accept exhibit identification data only from valid participating exhibit beacons. |
| SEC-02 | The system shall reject exhibit or device messages that have been modified, corrupted, or cannot be verified as authentic. |
| SEC-03 | The system shall protect saved visitor exhibit selections from unauthorized modification during storage or transfer. |
| SEC-04 | The handheld device shall accept only verified firmware updates from an authorized source. |

### Hardware Requirements Specification

##### Overview

The hardware shall provide the processing, wireless communication, physical input, storage, and power required for a visitor to interact with nearby exhibits using a screenless handheld device.

##### Definitions / Abbreviations

**Exhibit beacon:** A BLE device installed near an artwork or exhibit that periodically broadcasts an identifier associated with that exhibit.

##### Functionality

| ID | Description |
|----|-------------|
| HRS-01 | The handheld device shall include a BLE-capable microcontroller capable of running Zephyr and scanning for nearby exhibit beacons. |
| HRS-02 | The handheld device shall include a power source sufficient to operate for at least one full museum operating day between charges or battery replacements. |
| HRS-03 | The handheld device shall include at least one physical input that allows a visitor to save or otherwise interact with the currently detected exhibit without using a screen. |
| HRS-04 | The handheld device shall include nonvolatile storage sufficient to retain visitor exhibit selections during a museum visit and support required firmware updates. |

### Software Requirements Specification

##### Overview

The software shall identify the exhibit nearest to a visitor, process interactions performed through the screenless handheld device, maintain a record of selected exhibits, and coordinate Museum Mode on the visitor's phone.

##### Users

Museum visitors and museum staff/administrators.

##### Definitions / Abbreviations

**Museum Mode:** The state in which a museum-defined phone-use profile is active.

**Exhibit_ID:** A unique identifier associated with an artwork or exhibit and broadcast by its BLE beacon.

##### Functionality

| ID | Description |
|----|-------------|
| SRS-01 | The handheld device shall scan for participating BLE exhibit beacons and determine the visitor's current exhibit based on nearby beacon signals. |
| SRS-02 | The handheld device shall associate a visitor's physical input with the currently detected Exhibit_ID and store the resulting interaction for later retrieval. |
| SRS-03 | The system shall make exhibits saved using the handheld device available to the visitor for post-visit exploration. |
| SRS-04 | The phone software shall activate Museum Mode following the configured NFC entry interaction and restore normal phone access when the museum experience ends. |
