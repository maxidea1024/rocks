"""The three deck hands that send off the fighter of the starboard catapult.

Design: Docs/Design/SkyCarrierDemo.ko.md, "deck crew and catapult launch".
"""

# Engine carrier space: metres, +X the bow, +Y starboard; yaw in degrees; height scale. The clips face +Y at yaw 0.
# The order is the order of the roles: shooter (looks at the bow), director (looks at the cockpit), final checker (looks at the fighter).
SPOTS = [(14.5, 2.6, -90.0, 0.985), (21.5, 2.2, 50.0, 1.02), (2.7, 3.3, 0.0, 1.0)]

# The fighter of stage_fighter.PARKED that the catapult launches.
CATAPULT_FIGHTER = 1
