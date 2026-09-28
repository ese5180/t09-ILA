# ESE5180: IoT Venture

**Team Number:** 9

**Team Name:** ILA

| Team Member Name | Email Address       |
|------------------|---------------------|
| Amy Luo         | amyluo@engineering.upenn.edu           |
| Lori Brown        | blor@engineering.upenn.edu           |
| Ishani Wadhwa         | wadhwai@engineering.upenn.edu           |

**GitHub Repository URL:**
https://github.com/aluo13/t09-ILA 

## Concept Development

### Product Function
Mobile phones often undermine the social and cultural experiences they are meant to support, distracting users in spaces such as museums, theaters, and community gatherings. Our system combines a physical opt-in interaction with BLE-based proximity detection to activate and maintain venue-defined application restrictions while preserving relevant functions (e.g., audio guides, accessibility tools, emergency communication). This enables each space to shape phone use around the experience it wants to create.

### Target Market & Demographics

#### Who will be using your product? 
1. Primary users: Museum visitors who want to remain engaged with the physical experience while minimizing unnecessary phone distractions
2. Administrative users: Museum staff responsible for visitor or digital experience, who configure the venue's permitted and restricted functionality

#### Who will be purchasing your product?
1. Primary customers: U.S. museums and cultural institutions, particularly visitor-experience, digital-experience, and operations teams
2. Potential secondary markets: Theaters, concert venues, galleries, libraries, universities, restaurants, private-event hosts, and eventually consumers interested in digital minimalism or smart-home technology
3. Potential B2B pricing model: One-time hardware/setup fee + recurring software/device-management subscription
4. Potential B2C expansion: One-time purchase of a household beacon/hub with optional premium software features

#### Where in the world (or space!) would you deploy your product?
1. Primary deployment: U.S. museums, initially concentrating on museums in major Northeast metropolitan cities (e.g., Philadelphia, New York City, Baltimore, Boston, and Washington DC)
2. BLE beacons could be installed at museum entrances or within individual galleries/exhibit zones depending on the desired level of location specificity

#### How large is the market you’re targeting, in US dollars?
1. **TAM: ~$82.5M**
   - ~33,000 estimated U.S. museums × ~$2,500 estimated first-year revenue per museum
   - *$2,500 is a preliminary pricing assumption that will be refined following BOM, software-cost, stakeholder, and pricing analysis*

2. **SAM: ~$2.83M**
   - ~1,130 AAM-accredited museums × ~$2,500 estimated first-year revenue per museum
   - *Accreditation is used as an initial proxy for established institutions with formal operations, visitor-experience infrastructure, and greater capacity to adopt new technology*

#### How much of that market do you expect to capture, in US dollars?
1. SOM: ~$25K–$50K in initial first-year customer revenue
2. Initial geographic focus: major Northeast metropolitan cities (e.g., Philadelphia, New York City, Baltimore, Boston, and Washington DC); expand into additional US markets after validating demand 
3. 10–20 museums × ~$2,500 estimated first-year revenue


#### What competitors are already in the space?
1. Brick
  - Personal physical device that lets users manually activate app-blocking modes
  - Differentiation: user-controlled and individual; our system uses venue-based BLE profiles 

2. Yondr
  - Creates phone-free environments by physically securing visitors' phones in locking pouches
  - Differentatiation: removes access to phones altogether; our system is selective, preserves context-relevant functionality

3. Core differentiation
  - Venue-defined restrictions
  - Selective preservation of context-relevant phone functionality
  - Automatic BLE-based proximity detection


### Stakeholders
1. Contacted; awaiting responses: PMA, The Barnes Foundation, Penn Museum, Kimmel Center for the Performing Arts
2. Informal conversations with several (4) Penn students/classmates indicated interest in the concept and provided initial feedback on potential use cases

### System-Level Diagrams


### Security Requirements Specification

##### Overview 
The security system for our product shall ensure that only legitimate venue devices can trigger phone-use restrictions and that restriction messages cannot be modified or spoofed. 

##### Definitions / Abbreviations
N/A at the moment 

##### Functionality  

| ID     | Description                                                                                                                                                                                                               |
| ------ | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------ |
| SEC-01 | The system shall verify that a detected venue device is authorized before applying any venue profile.                                                                                                                 |
| SEC-02 | The system shall reject venue-profile messages that have been modified, corrupted, or cannot be verified as authentic.                                                                                                                                           |
| SEC-03 | The system shall not allow venue profiles to disable emergency communication or other designated essential phone functions.         |
| SEC-04 | The venue device shall accept only verified firmware updates from an authorized source.        

### Hardware Requirements Specification

##### Overview 
The hardware for our product shall provide the wireless communication, local input/output, processing, storage, and power required for a museum venue device to operate throughout normal use.

##### Definitions / Abbreviations
##### Functionality  

| ID     | Description                                                                                                                                                                                                               |
| ------ | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------ |
| HRS-01 | The venue device shall include a BLE-capable microcontroller capable of running the required embedded firmware.                                                                                                                 |
| HRS-02 | The venue device shall include a power source sufficient to operate for at least one full museum operating day between charges or battery replacements.                                                                                                                                           |
| HRS-03 | The venue device shall include a physical control for starting/ending or configuring Museum Mode and an LED indicator for device/mode status.        

### Software Requirements Specification

##### Overview 
The software for our product shall detect the appropriate museum context, activate and deactivate venue-defined phone restrictions, preserve relevant phone functionality, and support administration of the venue profile.

##### Users
Museum visitors, museum staff/administrators

##### Definitions / Abbreviations
Museum Mode: The state in which a museum-defined phone-use profile is active.

##### Functionality  

| ID     | Description                                                                                                                                                                                                               |
| ------ | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------ |
| SRS-01 | The system shall detect when a participating visitor enters or activates a participating venue context and shall identify the associated venue profile.                                                                                                                 |
| SRS-02 | The system shall activate Museum Mode by restricting the applications specified by the venue profile while preserving designated relevant functions such as audio guides, accessibility tools, cameras, and emergency communication.                                                                                                                                           |
| SRS-03 | The system shall deactivate Museum Mode and restore normal phone access when the user leaves the configured venue context or performs the configured exit interaction.                |
| SRS-04 | Museum staff shall be able to configure and update the venue profile that determines which applications or functions are restricted or preserved.    
