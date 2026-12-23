// Copyright 2025 swaroop. Personal Unreal Engine project inspired by VALORANT.


#include "CommonWeapon.h"

#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/BoxComponent.h"
#include "Camera/CameraComponent.h"
#include "Kismet/GameplayStatics.h"

#include "NiagaraFunctionLibrary.h"
#include "NiagaraComponent.h"
#include "Val_WeaponFireConfig.h"

#include "DrawDebugHelpers.h"
#include "Val_WeaponSFXConfig.h"
#include "AudioDevice.h"
#include "Sound/SoundWave.h"
#include "ValorantMechanics/Anim/Val_WeaponAnimInstace.h"

#include "ValorantMechanics/Player/Val_Character.h"
#include "ValorantMechanics/Player/PlayerComponents/Val_CharacterMovementComponent.h"
#include "ValorantMechanics/Core/Val_LocalPlayerSubsystem.h"
#include "ValorantMechanics/Core/Log.h"
#include "ValorantMechanics/Player/Controller/Val_PlayerController.h"
// #include "ValorantMechanics/Player/Controller/Val_PlayerController.h"

/**
 * staged recoil / spread patterns: Controlled -> Growing -> Saturated.
 * the nth bullet of a spray reads Controlled[n] while n is inside Controlled,
 * then Growing[n - C] inside Growing, then Saturated wraps forever on whatever
 * is left. a missing / empty stage simply has size 0 and is skipped.
 */
namespace
{
    using FPatternMap = TMap<ERecoilType, FGunRecoilMechanicPattern>;

    const TArray<FVector2D>* stagePoints(const FPatternMap& map, ERecoilType stage)
    {
        const FGunRecoilMechanicPattern* pattern = map.Find(stage);
        return pattern ? &pattern->Points : nullptr;
    }

    int32 stageSize(const FPatternMap& map, ERecoilType stage)
    {
        const TArray<FVector2D>* points = stagePoints(map, stage);
        return points ? points->Num() : 0;
    }

    // how many bullets it takes before this pattern is fully saturated
    int32 saturationStart(const FPatternMap& map)
    {
        return stageSize(map, ERecoilType::Controlled) + stageSize(map, ERecoilType::Growing);
    }

    FVector2D samplePattern(const FPatternMap& map, int32 shotIndex)
    {
        for (const ERecoilType stage : {ERecoilType::Controlled, ERecoilType::Growing})
        {
            const int32 size = stageSize(map, stage);
            if (shotIndex < size) return (*stagePoints(map, stage))[shotIndex];
            shotIndex -= size;
        }

        const TArray<FVector2D>* saturated = stagePoints(map, ERecoilType::Saturated);
        if (!saturated || saturated->Num() == 0) return FVector2D::ZeroVector;
        return (*saturated)[shotIndex % saturated->Num()];
    }
}


// Sets default values
ACommonWeapon::ACommonWeapon()
{
    PrimaryActorTick.bCanEverTick = false;

    weaponMesh = CreateDefaultSubobject<USkeletalMeshComponent>(TEXT("Weapon Mesh"));
    weaponMesh->CastShadow = false;
    weaponMesh->bCastDynamicShadow = false;
    weaponMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    weaponMesh->SetGenerateOverlapEvents(false);
    weaponMesh->SetSimulatePhysics(false);

    leftHandIK = CreateDefaultSubobject<USceneComponent>(TEXT("Left Hand IK Scene"));

    magazineMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Magazine Mesh"));
    magazineMesh->CastShadow = false;
    magazineMesh->bCastDynamicShadow = false;
    magazineMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    magazineMesh->SetGenerateOverlapEvents(false);
    magazineMesh->SetSimulatePhysics(false);

    extraMagazineMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Extra Magazine Mesh"));
    extraMagazineMesh->CastShadow = false;
    extraMagazineMesh->bCastDynamicShadow = false;
    extraMagazineMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    extraMagazineMesh->SetGenerateOverlapEvents(false);
    extraMagazineMesh->SetSimulatePhysics(false);

    scopeMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Scope Mesh"));
    scopeMesh->CastShadow = false;
    scopeMesh->bCastDynamicShadow = false;
    scopeMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    scopeMesh->SetGenerateOverlapEvents(false);
    scopeMesh->SetSimulatePhysics(false);

    collisionBox = CreateDefaultSubobject<UBoxComponent>(TEXT("Collision Box"));
    collisionBox->SetCollisionEnabled(ECollisionEnabled::NoCollision);


    _applyRenderOnTopParams_(true);

    this->_setupAttachments_();
}


#pragma region PUBLIC_GETTER_FUNCTIONS

USceneComponent* ACommonWeapon::getLeftHandIKComponent() const { return leftHandIK.Get(); }
UVal_WeaponFireConfig* ACommonWeapon::getWeaponFireConfig() const { return _weaponConfig.Get(); }
EWeaponType ACommonWeapon::getWeaponType() const { return _weaponType; }
EWeaponPickupType ACommonWeapon::getWeaponPickupType() const { return _weaponPickupType; }
UVal_WeaponAnimConfig* ACommonWeapon::getAnimAsset() const { return _animConfig; }

EFireMode ACommonWeapon::getWeaponFireMode() const
{
    return _weaponConfig ? _weaponConfig->fireMode : EFireMode::Manual;
}

float ACommonWeapon::getWeaponRunSpeed()
{
    // a weapon with no fire config (e.g. melee), or one whose runSpeed hasn't
    // been authored yet (still the 0.0f default), has no usable speed of its
    // own - fall back to the character's base movement speed rather than
    // freezing movement by writing a 0 into MaxWalkSpeed.
    if (_weaponConfig && _weaponConfig->runSpeed > 0.f) return _weaponConfig->runSpeed;
    const auto* movement = _ownerCharacter_ ? _ownerCharacter_->GetValMovementComponent() : nullptr;
    return movement ? movement->movementProperties.runSpeed : 0.f;
}

float ACommonWeapon::getWeaponWalkSpeed()
{
    if (_weaponConfig && _weaponConfig->runSpeed > 0.f) return _weaponConfig->runSpeed * .67f;
    const auto* movement = _ownerCharacter_ ? _ownerCharacter_->GetValMovementComponent() : nullptr;
    return movement ? movement->movementProperties.walkSpeed : 0.f;
}

USoundBase* ACommonWeapon::getRandomAttackSound() const
{
    if (!_sfxConfig || _sfxConfig->attack.Num() == 0) return nullptr;
    if (_sfxConfig->attack.Num() == 1) return _sfxConfig->attack[0].Get();
    return _sfxConfig->attack[FMath::RandRange(0, _sfxConfig->attack.Num() - 1)].Get();
}

#pragma endregion //PUBLIC_GETTER_FUNCTIONS


void ACommonWeapon::fireStart()
{
    LOGObjName(this, LogActor, Display, "weapon fire down");
    _isFireHeld = true;

    if (!_canFire())
    {
        if (_weaponConfig && _currMagAmmoCount_ == 0)
            LOGObjName(this, LogActor, Display, "cannot fire: no ammo");
        return;
    }

    // a press that lands inside the cooldown window must NOT be swallowed -
    // it's scheduled for the moment the cooldown ends instead.
    const float wait = _getCooldownRemaining();
    FTimerManager& timers = GetWorldTimerManager();

    if (_weaponConfig->fireMode == EFireMode::Automatic)
    {
        float firstDelay = wait;
        if (wait <= 0.f)
        {
            _perGunShootBullet();       // first bullet goes out immediately
            if (!_canFire()) return;    // that bullet emptied the mag - nothing to schedule
            firstDelay = _getCooldownRemaining();
        }

        timers.SetTimer(
            _timerHandle_handleRefire_,
            this,
            &ACommonWeapon::_perGunShootBullet,
            _getFireInterval(),
            true,
            firstDelay
        );
    }
    else if (wait <= 0.f)
        _perGunShootBullet();
    else
        // if manual / semi-auto clicked slightly early: buffer it
        timers.SetTimer(_timerHandle_handleRefire_, this, &ACommonWeapon::_perGunShootBullet, wait, false);
}

void ACommonWeapon::fireEnd()
{
    LOGObjName(this, LogActor, Display, "weapon fire stop");
    _isFireHeld = false;
    _lastRecoilMovementJitter = FVector2D::ZeroVector;

    GetWorldTimerManager().ClearTimer(_timerHandle_handleRefire_);

    // after letting go, the next shot can't come sooner than fireCooldownTime
    // after the LAST bullet (never shortens the normal fireRate gap)
    if (_weaponConfig)
        _nextShotTime = FMath::Max(_nextShotTime, _lastShotTime + static_cast<double>(_weaponConfig->fireCooldownTime));

    // only leave Firing - releasing the mouse mid-reload / mid-equip must not
    // interrupt those states back to Idle (that let you shoot while reloading)
    if (_weaponState == EWeaponState::Firing)
        _updateState(EWeaponState::Idle);
}


void ACommonWeapon::tryWeaponReload()
{
    // only reload if the mag is not already full, we have spare mags
    // and that we can actually reload
    if (!_weaponConfig ||
        _currMagCount_ == 0 ||
        _currMagAmmoCount_ >= _weaponConfig->magSize ||
        _weaponState == EWeaponState::Equip_Default ||
        _weaponState == EWeaponState::Equip_Fast ||
        _weaponState == EWeaponState::Reloading ||
        _weaponState == EWeaponState::Blocked
    )
        return;

    // stop any running auto-fire loop; _onWeaponReloaded() restarts it if the trigger is still held
    GetWorldTimerManager().ClearTimer(_timerHandle_handleRefire_);

    _updateState(EWeaponState::Reloading);
    GetWorldTimerManager().SetTimer(
        _timerHandle_handleReload_,
        this,
        &ACommonWeapon::_onWeaponReloaded,
        _weaponConfig ? _weaponConfig->reloadTime : 1.f,
        false
    );
    LOGObjName(this, LogActor, Display, "reloading weapon; remaining mags: %d, current ammo: %d", _currMagCount_,
               _currMagAmmoCount_);
}

bool ACommonWeapon::tryWeaponPickUp(AVal_Character* ownerCharacter)
{
    /*
     * doing this on pickup method because once dropped, the material properties will create issues with rendering
     * we remove these values on drop
     */
    _applyRenderOnTopParams_(true);

    _ownerCharacter_ = ownerCharacter;
    SetOwner(_ownerCharacter_);

    _preloadAttackSounds_(true);
    return true;
}

bool ACommonWeapon::tryWeaponDrop()
{
    if (!canDrop()) return false;

    _applyRenderOnTopParams_(false);

    _ownerCharacter_ = nullptr;
    SetOwner(nullptr);
    return true;
}

// TODO implement
bool ACommonWeapon::trySwitchFireMode(EFireMode newMode)
{
    return false;
}

// assuming that the player can equip this weapon,
// we just proceed to equip this, because the player calls this function
void ACommonWeapon::weaponEquip(EEquipType type)
{
    PrimaryActorTick.bCanEverTick = true;
    SetActorHiddenInGame(false);

    _isEquipActive_ = true;
    _resetRecoil();
    _broadcastAssetChanged();

    if (type == EEquipType::EquipFast)
    {
        _updateState(EWeaponState::Equip_Fast);
        // add timer for length Equip_Fast
        GetWorldTimerManager().SetTimer(
            _timerHandle_handleEquip_,
            this,
            &ACommonWeapon::_onWeaponEquipped,
            _weaponConfig ? _weaponConfig->equipTimeFast : 0.1f,
            false
        );
    }
    else
    {
        _updateState(EWeaponState::Equip_Default);
        // add timer for length Equip_Default
        GetWorldTimerManager().SetTimer(
            _timerHandle_handleEquip_,
            this,
            &ACommonWeapon::_onWeaponEquipped,
            _weaponConfig ? _weaponConfig->equipTimeDefault : 0.1f,
            false
        );
    }
}

void ACommonWeapon::weaponUnequip()
{
    PrimaryActorTick.bCanEverTick = false;
    SetActorHiddenInGame(true);
    _isFireHeld = false;
    _isEquipActive_ = false;

    GetWorldTimerManager().ClearTimer(_timerHandle_handleEquip_);
    GetWorldTimerManager().ClearTimer(_timerHandle_handleRefire_);
    GetWorldTimerManager().ClearTimer(_timerHandle_handleReload_); // swapping away cancels an in-progress reload
    _updateState(EWeaponState::None);

    _resetRecoil();
}

// Called when the game starts or when spawned
void ACommonWeapon::BeginPlay()
{
    Super::BeginPlay();

    _weaponAnimInst = Cast<UVal_WeaponAnimInstace>(weaponMesh->GetAnimInstance());
    if (_weaponConfig)
    {
        _currMagAmmoCount_ = static_cast<uint8>(FMath::Clamp(_weaponConfig->magSize, 0, 255));
        _currMagCount_ = static_cast<uint8>(FMath::Clamp(_weaponConfig->magCount, 0, 255));
    }

    _preloadAttackSounds_(false);
}


// Called every frame
void ACommonWeapon::Tick(float DeltaTime)
{
    Super::Tick(DeltaTime);

    _updateRecoilVisual(DeltaTime);

    if (GEngine && _isEquipActive_)
    {
        GEngine->AddOnScreenDebugMessage(
            -1,
            0.f,
            FColor::White,
            FString::Printf(
                TEXT("current weapon: %s"),
                *StaticClass()->GetName()
            ));
        GEngine->AddOnScreenDebugMessage(
            -1,
            0.f,
            FColor::White,
            FString::Printf(
                TEXT("weapon state: %s"),
                *StaticEnum<EWeaponState>()->GetDisplayNameTextByValue(static_cast<int8>(_weaponState)).ToString()
            ));
        GEngine->AddOnScreenDebugMessage(
            -1,
            0.f,
            FColor::White,
            FString::Printf(
                TEXT("bullet count: %d"),
                _currMagAmmoCount_
            ));
    }
}


void ACommonWeapon::_onWeaponEquipped()
{
    _updateState(EWeaponState::Idle);
    if (_isFireHeld) fireStart();

    receiveOnWeaponEquipped();
    // whatever to do further    
}

void ACommonWeapon::_onWeaponReloaded()
{
    _updateState(EWeaponState::Idle);
    LOGObjName(this, LogActor, Display, "weapon reloaded");

    if (_currMagCount_ > 0)
        --_currMagCount_;

    _currMagAmmoCount_ = _weaponConfig->magSize;

    if (_isFireHeld)
    {
        fireStart();
        LOGObjName(this, LogActor, Display, "weapon reloaded and fire is held down");
    }
    receiveOnWeaponReloaded();
}

void ACommonWeapon::_onBulletShot(bool bHitSomething)
{
    if (auto* sound = getRandomAttackSound())
        UGameplayStatics::PlaySoundAtLocation(GetWorld(), sound, GetActorLocation());
    receiveOnBulletShot(bHitSomething, hit);
}


void ACommonWeapon::_updateState(EWeaponState newState)
{
    if (newState != EWeaponState::None && !_isEquipActive_) return;

    _weaponState = newState;
    if (_weaponAnimInst)
        _weaponAnimInst->updateWeaponStateChange(newState);

    // fire the character-level delegate (one-param consumed by AnimInstance)
    if (_ownerCharacter_)
    {
        _ownerCharacter_->getOnWeaponStateChangedDelegate()->Broadcast(newState);
        LOGObjName(this, LogActor, Display, "broadcasting state change to owner characters delegate: %d",
                   static_cast<uint8>(newState));
        LOGObjName(
            this,
            LogActor,
            Display,
            "broadcasting on character: %p, bound: %d",
            _ownerCharacter_.Get(),
            _ownerCharacter_->getOnWeaponStateChangedDelegate()->IsBound()
        );
    }
}


void ACommonWeapon::_broadcastAssetChanged()
{
    if (!_ownerCharacter_) return;
    _ownerCharacter_->getOnWeaponChangedDelegate()->Broadcast(_animConfig);
}

void ACommonWeapon::_reduceMagAmmoCount(uint8 count)
{
    _currMagAmmoCount_ = (count >= _currMagAmmoCount_) ? 0 : static_cast<uint8>(_currMagAmmoCount_ - count);
}

void ACommonWeapon::_reduceMagCount(uint8 count)
{
    if (_currMagCount_ > 0)
        _currMagCount_ -= count;
}

FVector ACommonWeapon::_viewModelWPO(const FVector worldPos) const
{
    FMinimalViewInfo view;

    if (_ownerCharacter_ && _ownerCharacter_->characterMeshCamera)
    {
        const AVal_PlayerController* pc = Cast<AVal_PlayerController>(_ownerCharacter_->GetController());
        if (pc && pc->PlayerCameraManager)
            view = pc->PlayerCameraManager->GetCameraCacheView();
    }
    else
        return FVector::ZeroVector;

    /**
     * following calculations are derived from the FOV/CLIP fix material function at:
     * /Game/Content/Common/MF_FOV_and_clip_fix
     *
     * credits to Jack French for the code
     * [https://www.youtube.com/watch?v=zqfzvHCcvZs]
     */
    const FRotationMatrix R(view.Rotation);
    const FVector fwd = R.GetScaledAxis(EAxis::X);
    const FVector right = R.GetScaledAxis(EAxis::Y);
    const FVector up = R.GetScaledAxis(EAxis::Z);

    const FVector p = (worldPos - view.Location);

    // fov correction
    const float TanCur = FMath::Tan(FMath::DegreesToRadians(view.FOV * 0.5f));
    const float TanTarget = FMath::Tan(FMath::DegreesToRadians(targetFOV * 0.5f));
    const float Ratio = TanCur / TanTarget;
    const FVector Axial = fwd * FVector::DotProduct(p, fwd);
    const FVector Q = Axial + (p - Axial) * Ratio;

    // depth calc
    const float Near = GNearClippingPlane;
    const FVector Dir = Q.GetSafeNormal();
    const float CosT = FVector::DotProduct(Dir, fwd);
    const FVector NearPt = (Dir / CosT) * Near;
    const FVector D = Q - NearPt;
    const float Step = (FVector::DotProduct(D, fwd) <= 0.f) ? 1.f : 0.f;
    const float S = FMath::Max(Step, targetRenderScaleInDepth);

    return view.Location + NearPt + D * S;
}

FVector ACommonWeapon::_alignPosToWPO(const FVector worldPosOfBone) const
{
    FMinimalViewInfo view;
    
    if (_ownerCharacter_ && _ownerCharacter_->characterMeshCamera)
    {
        const AVal_PlayerController* pc = Cast<AVal_PlayerController>(_ownerCharacter_->GetController());
        if (pc && pc->PlayerCameraManager)
            view = pc->PlayerCameraManager->GetCameraCacheView();
    }
    else
        return worldPosOfBone;
    
    // A = worldPosOfBone
    // B = _viewModelWPO(A)
    const FVector fwd = view.Rotation.Vector();
    const FVector B = _viewModelWPO(worldPosOfBone);
    
    const float dA = FVector::DotProduct(worldPosOfBone - view.Location, fwd);
    const float dB = FVector::DotProduct(B - view.Location, fwd);
    
    if (dA <= 0.f || dB <= KINDA_SMALL_NUMBER)
        return worldPosOfBone;
    
    return view.Location + (B - view.Location) * dA/dB;
}


/*
 * resolves the trace and spawns its vfx. sfx - and anything else some weapon
 * wants to do differently on a shot - goes through the overridable
 * _onBulletShot(), not in here.
 */
void ACommonWeapon::_shootBullet(
    /**
     * this shot's independent random spread jitter (degrees, yaw/pitch) - on
     * top of whatever the accumulated recoil target currently is.
     * 
     * never accumulates between shots; it's calc'd fresh each time in
     * _perGunShootBullet() and only ever affects *this* one trace.
     */
    const FVector2D& spreadOffset
)
{
    if (!_ownerCharacter_ || !_weaponConfig || _currMagAmmoCount_ <= 0) return;

    FCollisionQueryParams queryParams = FCollisionQueryParams(SCENE_QUERY_STAT(WeaponTrace), false, _ownerCharacter_);

    const auto& e = _ownerCharacter_->characterMeshCamera;
    if (!e) return;

    const FVector startPoint = e->GetComponentLocation();
    const FVector endPoint = _getAimDirectionForShot(spreadOffset) * _weaponConfig->maxRange + startPoint;

    const bool bHitSomething = GetWorld()->LineTraceSingleByChannel(hit, startPoint, endPoint, ECC_Visibility,
                                                                    queryParams);

    if (bHitSomething && impactParticle)
    {
        UNiagaraFunctionLibrary::SpawnSystemAtLocation(
            GetWorld(),
            impactParticle,
            hit.ImpactPoint,
            hit.ImpactNormal.Rotation(),
            FVector(1, 1, 1),
            true,
            true,
            ENCPoolMethod::AutoRelease,
            true);
    }


    if (muzzleParticle)
    {
        UNiagaraComponent* spawnedSystem = UNiagaraFunctionLibrary::SpawnSystemAttached(
            muzzleParticle,
            weaponMesh,
            _socketData.muzzleSocket,
            FVector::ZeroVector,
            FRotator::ZeroRotator,
            FVector(100.0f, 100.0f, 100.0f),
            EAttachLocation::SnapToTarget,
            true,
            ENCPoolMethod::AutoRelease,
            true,
            true
        );
        // SpawnSystemAttached can return null if the pool is exhausted
        if (spawnedSystem) spawnedSystem->Activate();
    }

    _onBulletShot(bHitSomething);

    _reduceMagAmmoCount(1);

    LOGObjName(this, LogActor, Display, "bullet shot; current ammo: %d", _currMagAmmoCount_);
    LOGObjName(this, LogTemp, Warning, "weapon trace start: %s", *startPoint.ToString());
    LOGObjName(this, LogTemp, Warning, "weapon trace end:   %s", *endPoint.ToString());
}

void ACommonWeapon::_perGunShootBullet()
{
    if (!_canFire())
    {
        GetWorldTimerManager().ClearTimer(_timerHandle_handleRefire_);
        if (_weaponState == EWeaponState::Firing)
            _updateState(EWeaponState::Idle);
        return;
    }

    // fireStart() uses this to schedule a press that lands inside the cooldown window
    // fireEnd() uses _lastShotTime for fireCooldownTime
    const double now = GetWorld()->GetTimeSeconds();
    _lastShotTime = now;
    _nextShotTime = now + FMath::Max(_weaponConfig->fireRate, 0.f);

    _updateState(EWeaponState::Firing);
    LOGObjName(this, LogActor, Display, "_perGunShootBullet with ammo count: %d", _currMagAmmoCount_);

    const bool isCrouched = _ownerCharacter_ && _ownerCharacter_->bIsCrouched;

    const int32 shotIndex = FMath::FloorToInt(_bulletHeat);
    FVector2D recoilJitter, recoilMovementJitter = FVector2D::ZeroVector;

    const UVal_WeaponFireConfig* w = _weaponConfig;
    if (w)      // recoil
    {
        const float recoilRandomness = isCrouched
            ? w->recoilPatternRandomnessFactorWhenCrouched
            : w->recoilPatternRandomnessFactor;

        if (recoilRandomness > 0.f)
        {
            const FVector2D recoilBase = samplePattern(w->recoilPattern, shotIndex) * recoilRandomness * w->recoilStrength;

            const FVector2D recVariation = w->recoilPatternMinMaxVariation;
            recoilJitter = FVector2D(
                FMath::FRandRange(recVariation.X, recVariation.Y),
                FMath::FRandRange(recVariation.X, recVariation.Y));
            
            const float recMoveVariation = w->recoilPatternRandomnessFactorWhenMoving;
            if (!_ownerCharacter_->GetVelocity().IsNearlyZero())
                recoilMovementJitter = FVector2D(
                FMath::FRandRange(-recMoveVariation, recMoveVariation),
                FMath::FRandRange(-recMoveVariation, recMoveVariation));
            
            _recoilTargetOffset += recoilBase + recoilJitter + recoilMovementJitter - _lastRecoilMovementJitter;
            _lastRecoilMovementJitter = recoilMovementJitter;
        }
    }

    FVector2D spreadOffsetThisShot = FVector2D::ZeroVector;
    if (w)      // bullet spread
    {
        const float spreadRandomness = isCrouched
            ? w->bulletSpreadRandomnessFactorWhenCrouched
            : w->bulletSpreadRandomnessFactor;

        if (spreadRandomness > 0.f)
        {
            FVector2D spreadBase = FVector2D::ZeroVector;
            if (shotIndex == 0 && _ownerCharacter_->GetVelocity().IsNearlyZero())
                spreadBase = FVector2D(w->firstShotSpread_HipFire, w->firstShotSpread_HipFire);
            else
                spreadBase = samplePattern(w->bulletSpreadPattern, shotIndex) * spreadRandomness * w->bulletSpreadStrength;

            const FVector2D bulletVariation = w->bulletSpreadMinMaxVariation;
            FVector2D bulletMovementJitter = FVector2D::ZeroVector;
            FVector2D bulletJitter = FVector2D(
                FMath::FRandRange(bulletVariation.X, bulletVariation.Y),
                FMath::FRandRange(bulletVariation.X, bulletVariation.Y));
            bulletJitter.X = FMath::Abs<double>(bulletJitter.X) * FMath::Sign(recoilJitter.X);
            bulletJitter.Y = FMath::Abs<double>(bulletJitter.Y) * FMath::Sign(recoilJitter.Y);
            
            const float bulletMoveVariation = w->bulletSpreadRandomnessFactorWhenMoving;
            if (!_ownerCharacter_->GetVelocity().IsNearlyZero())
            {
                bulletMovementJitter = FVector2D(
                    FMath::FRandRange(-bulletMoveVariation, bulletMoveVariation),
                    FMath::FRandRange(-bulletMoveVariation, bulletMoveVariation));
                bulletMovementJitter.X = FMath::Abs<double>(bulletMovementJitter.X) * FMath::Sign(recoilMovementJitter.X);
                bulletMovementJitter.Y = FMath::Abs<double>(bulletMovementJitter.Y) * FMath::Sign(recoilMovementJitter.Y);
            }

            spreadOffsetThisShot = spreadBase + bulletJitter + bulletMovementJitter;
        }
    }

    _bulletHeat += 1.f;

    _shootBullet(spreadOffsetThisShot);

    if (_ownerCharacter_)
        _ownerCharacter_->getOnBulletFiredDelegate()->Broadcast(_recoilTargetOffset + spreadOffsetThisShot);
}


/**
 * a bullet can never be shot if 
 * (empty mag, reload, equip, block, fire released)
 */
bool ACommonWeapon::_canFire() const
{
    if (!_weaponConfig ||
        _weaponState == EWeaponState::Equip_Default ||
        _weaponState == EWeaponState::Equip_Fast ||
        _weaponState == EWeaponState::Reloading ||
        _weaponState == EWeaponState::Blocked)
        return false;

    return _currMagAmmoCount_ > 0;
}

bool ACommonWeapon::_isWeaponOnCooldown() const
{
    return _getCooldownRemaining() > 0.f;
}

// seconds until the next bullet can be shot (0 = ready)
float ACommonWeapon::_getCooldownRemaining() const
{
    const UWorld* world = GetWorld();
    if (!world) return 0.f;
    return static_cast<float>(FMath::Max(0.0, _nextShotTime - world->GetTimeSeconds()));
}

float ACommonWeapon::_getFireInterval() const
{
    // SetTimer treats a rate <= 0 as "clear the timer", so never hand it 0
    return _weaponConfig ? FMath::Max(_weaponConfig->fireRate, 0.01f) : 0.1f;
}


/**
 * ticked every frame while this weapon is equipped
 *  1. cool _bulletHeat (the spray's bullet counter) back down
 *  2. once the spray is over, decay the *target* offset back to zero over
 *     recoilResetDuration
 *  3. lerp the visual offset toward whatever the target currently is - this
 *     is the only place that ever calls SetLookInput for recoil
 *
 * "spray is over" = trigger released OR the gun can't fire anymore (mag empty,
 * reloading, equipping...). a held trigger on an empty gun is not a spray.
 */
void ACommonWeapon::_updateRecoilVisual(float DeltaTime)
{
    if (!_ownerCharacter_ || !_weaponConfig) return;

    const UWorld* world = GetWorld();
    if (!world) return;

    const bool bAuto = _weaponConfig->fireMode == EFireMode::Automatic;
    const bool bTriggerSpraying = _isFireHeld && _canFire();
    const float resetDuration = FMath::Max(_weaponConfig->recoilResetDuration, KINDA_SMALL_NUMBER);
    const bool bResetWindowElapsed = (world->GetTimeSeconds() - _lastShotTime) >= resetDuration;

    // semi/manual have no spray to sustain: once recoilResetDuration has passed
    // since the last bullet they settle even if the button is still down.
    const bool bCooling = !bTriggerSpraying || (!bAuto && bResetWindowElapsed);

    // --- 1. bullet counter
    if (_bulletHeat > 0.f)
    {
        if (bAuto && !bTriggerSpraying)
        {
            /**
             * gradual: Saturated -> Growing -> Controlled.
             * 
             * heat is first pulled down to where Saturated begins
             * (wrapping saturated bullets don't buy extra cool-down time),
             * then drains linearly so that the whole Controlled+Growing span takes recoilResetDuration
             */
            const float start = static_cast<float>(FMath::Max(
                saturationStart(_weaponConfig->recoilPattern),
                saturationStart(_weaponConfig->bulletSpreadPattern)));

            if (start <= 0.f)
                _bulletHeat = 0.f;
            else
            {
                _bulletHeat = FMath::Min(_bulletHeat, start);
                _bulletHeat = FMath::Max(0.f, _bulletHeat - (start / resetDuration) * DeltaTime);
            }
        }
        else if (!bAuto && bResetWindowElapsed)
        {
            _bulletHeat = 0.f; // semi/manual: pattern restarts after recoilResetDuration
        }
    }

    // --- 2. recoil offset decay
    if (bCooling && !_recoilTargetOffset.IsNearlyZero())
    {
        const float decayAlpha = FMath::Clamp(DeltaTime / resetDuration, 0.f, 1.f);
        _recoilTargetOffset = FMath::Lerp(_recoilTargetOffset, FVector2D::ZeroVector, decayAlpha);

        if (_recoilTargetOffset.SizeSquared() < KINDA_SMALL_NUMBER)
            _recoilTargetOffset = FVector2D::ZeroVector;
    }

    // --- 3. visual lerp
    if (_recoilAppliedOffset.Equals(_recoilTargetOffset, KINDA_SMALL_NUMBER)) return;

    const float applyAlpha = FMath::Clamp(DeltaTime * _weaponConfig->recoilApplySpeed, 0.f, 1.f);
    _recoilAppliedOffset = FMath::Lerp(_recoilAppliedOffset, _recoilTargetOffset, applyAlpha);

    const FRotator base = _ownerCharacter_->getLastLookRotator(); // clean, recoil-free aim
    _ownerCharacter_->SetLookInput(FVector2D(base.Yaw, base.Pitch) + _recoilAppliedOffset, false);
}


// snaps everything back to zero recoil - called on equip and on unequip
void ACommonWeapon::_resetRecoil()
{
    _recoilTargetOffset = FVector2D::ZeroVector;
    _recoilAppliedOffset = FVector2D::ZeroVector;
    _bulletHeat = 0.f;

    if (_ownerCharacter_)
    {
        const FRotator base = _ownerCharacter_->getLastLookRotator();
        _ownerCharacter_->SetLookInput(FVector2D(base.Yaw, base.Pitch), false);
    }
}


/**
 * where *this* shot should go
 * - independent of whatever the visual camera transform currently looks like mid-lerp.
 * combines the accumulated recoil target with this one shot's independent spread jitter.
 */
FVector ACommonWeapon::_getAimDirectionForShot(const FVector2D& spreadOffset) const
{
    if (!_ownerCharacter_) return FVector::ForwardVector;

    const FRotator base = _ownerCharacter_->getLastLookRotator();
    const FVector2D total = _recoilTargetOffset + spreadOffset;
    const FRotator aim(
        FMath::Clamp(base.Pitch + total.Y, -89.999f, 89.999f),
        base.Yaw + total.X,
        0.f
    );
    return aim.Vector();
}


void ACommonWeapon::_setupAttachments_() const
{
    magazineMesh->SetupAttachment(weaponMesh, _socketData.magazineMainSocket);
    extraMagazineMesh->SetupAttachment(weaponMesh, _socketData.magazineExtraSocket);
    scopeMesh->SetupAttachment(weaponMesh, _socketData.reflexSocket);
    collisionBox->SetupAttachment(weaponMesh);
    leftHandIK->SetupAttachment(weaponMesh, _socketData.leftHandTargetSocket);
}

void ACommonWeapon::_preloadAttackSounds_(bool bSynchronous) const
{
    // if (!_sfxConfig) return;
    //
    // const UWorld* world = GetWorld();
    // FAudioDeviceHandle audioDevice = world ? world->GetAudioDevice() : FAudioDeviceHandle();
    // if (!audioDevice) return;
    //
    // for (const auto& sound : _sfxConfig->attack)
    // {
    //     USoundWave* wave = Cast<USoundWave>(sound.Get());
    //     if (!wave) continue;
    //
    //     if (wave->IsStreaming())
    //     {
    //         LOGObjName(this, LogTemp, Warning,
    //             "attack sfx %s is set to stream - Precache can't preload it, turn streaming off or set Loading Behavior to Retain on Load",
    //             *wave->GetName());
    //         continue;
    //     }
    //
    //     audioDevice->Precache(wave, bSynchronous, /* bTrackFirstRequest */ true, /* bForceFullDecompression */ true);
    // }
}

void ACommonWeapon::_applyRenderOnTopParams_(bool isPickup)
{
    auto createAndApply = [&, isPickup](UMeshComponent* mesh, UMaterialInstanceDynamic*& mid)
    {
        if (!mesh) return;

        if (!mid)
        {
            UMaterialInterface* base_mat = mesh->GetMaterial(0);
            if (!base_mat) return;
            mid = UMaterialInstanceDynamic::Create(base_mat, this);
            mesh->SetMaterial(0, mid);
        }

        mid->SetScalarParameterValue(TEXT("Target FOV"), isPickup ? targetFOV : 90.f);
        mid->SetScalarParameterValue(TEXT("Scale in Depth"), isPickup ? targetRenderScaleInDepth : 1.f);
    };

    createAndApply(weaponMesh, _midBody_);
    createAndApply(magazineMesh, _midMag_);
    createAndApply(extraMagazineMesh, _exMidMag_);
    createAndApply(scopeMesh, _midScope_);
}


#pragma region derived weapons
APrimaryWeapon::APrimaryWeapon()
{
    PrimaryActorTick.bCanEverTick = true;

    _weaponType = EWeaponType::Primary;
    _weaponPickupType = EWeaponPickupType::Pickupable;
}

ASecondaryWeapon::ASecondaryWeapon()
{
    PrimaryActorTick.bCanEverTick = true;

    _weaponType = EWeaponType::Secondary;
    _weaponPickupType = EWeaponPickupType::Pickupable;
}

ATacticalKnife::ATacticalKnife()
{
    PrimaryActorTick.bCanEverTick = true;

    _weaponType = EWeaponType::Melee;
    _weaponPickupType = EWeaponPickupType::NonPickupable;
}

#pragma endregion
