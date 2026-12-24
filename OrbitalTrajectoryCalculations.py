"""
The only purpose of this program was to figure out the math for my usable frames black hole sim.
If you run this, it'll just be a green ball traveling in an elliptical orbit around a mass. 
The travel is not realistic whatsoever, just constant travel speed.
"""



import pygame
import numpy as np
from math import sqrt, atan2, cos, sin

#pygame
pygame.init()
half_width = 360
half_height = 360
screen = pygame.display.set_mode((half_width*2, half_height*2))
clock = pygame.time.Clock()
running = True


# Starting State
Position = np.array([-10.0, 10.0]) #R
Initial_Global_Angle = atan2(Position[1], Position[0])
Unit_Position = Position / np.linalg.norm(Position) #r
Velocity = np.array([5.0, -2.0]) #v

# units
m = 400 # GM
L = 1E-2 # step length
VSCALE = 15 # math to visual multiplier
VRADIUS = 5

# Calculations
SAM = np.cross(Position,Velocity) #h: Specific Angular Momentum
S = SAM/m * np.dot(Velocity, Unit_Position)
C = SAM**2/np.linalg.norm(Position)/m - 1
Eccentricity = sqrt(S**2 + C**2) #e
Start_Angle = atan2(S, C) #t0
Angle = Start_Angle
Periapsis_Angle = Initial_Global_Angle - Start_Angle
print(Eccentricity)

# Helpers
def R(t):
    return SAM**2/m /(1+Eccentricity*cos(t))
def dtheta(theta):
    A = Eccentricity*cos(theta) + 1
    B = 1+2*Eccentricity*cos(theta) + Eccentricity**2
    return np.sign(SAM) * L*m*A**2/SAM**2/sqrt(B)

# math coords to pygame
def displayCoords(X: np.array):
    return (
        half_width + X[0] * VSCALE, 
        half_height - X[1] * VSCALE
        )

while running:
    for event in pygame.event.get():
        if event.type == pygame.QUIT:
            running = False
    screen.fill("white")
    pygame.draw.circle(screen, "green", displayCoords(Position), VRADIUS)
    pygame.draw.circle(screen, "black", (half_width,half_height), VRADIUS)
    if (Eccentricity < 1 or Position[0] > -(half_width+VRADIUS)/VSCALE and Position[0] < (half_width+VRADIUS)/VSCALE and
        Position[1] > -(half_height+VRADIUS)/VSCALE and Position[1] < (half_height+VRADIUS)/VSCALE):
        Angle += dtheta(Angle)
    distance = R(Angle)
    Global_Angle = Angle + Periapsis_Angle
    Position[0] = distance * cos(Global_Angle)
    Position[1] = distance * sin(Global_Angle)
    pygame.display.flip()
    #clock.tick(280)

pygame.quit()
