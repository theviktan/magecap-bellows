import math

import bellows


class Orbit(bellows.Script):
    """Moves the entity in a horizontal circle (used for the colored lights)."""

    radius: float = 3.0
    speed: float = 0.6                       # Radians per second
    phase: float = 0.0
    height: float = 1.5
    center: bellows.Vec3 = bellows.Vec3(0.0, 0.0, 0.0)
    around: bellows.Entity = None            # Circles this entity, center being an offset from it

    def on_update(self, dt: float):
        angle = self.phase + bellows.time() * self.speed
        middle = self.around.position + self.center if self.around else self.center
        self.entity.position = middle + bellows.Vec3(math.cos(angle) * self.radius, self.height, math.sin(angle) * self.radius)
